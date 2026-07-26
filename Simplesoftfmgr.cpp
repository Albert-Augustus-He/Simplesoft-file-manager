#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <iostream>
#include <string>          // ← 必须包含，否则 std::wstring 未定义
#include <vector>
#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

// ==================== 工具函数 ====================
bool is_directory(const fs::path& p) {
	std::error_code ec;
	return fs::is_directory(p, ec);
}

std::vector<fs::directory_entry> list_dir(const fs::path& dir) {
	std::vector<fs::directory_entry> entries;
	std::error_code ec;
	if (!fs::is_directory(dir, ec)) return entries;
	for (const auto& entry : fs::directory_iterator(dir, ec)) {
		entries.push_back(entry);
	}
	std::sort(entries.begin(), entries.end(),
			  [](const fs::directory_entry& a, const fs::directory_entry& b) {
				  bool a_dir = a.is_directory();
				  bool b_dir = b.is_directory();
				  if (a_dir != b_dir) return a_dir;
				  return a.path().filename() < b.path().filename();
			  });
	return entries;
}

std::string wstring_to_utf8(const std::wstring& wstr) {
	if (wstr.empty()) return {};
	int size = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
	std::string result(size, 0);
	WideCharToMultiByte(CP_UTF8, 0, wstr.data(), (int)wstr.size(), result.data(), size, nullptr, nullptr);
	return result;
}

std::wstring utf8_to_wstring(const std::string& str) {
	if (str.empty()) return {};
	int size = MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), nullptr, 0);
	std::wstring result(size, 0);
	MultiByteToWideChar(CP_UTF8, 0, str.data(), (int)str.size(), result.data(), size);
	return result;
}

std::string truncate_utf8(const std::string& s, size_t max_width) {
	if (s.size() <= max_width) return s;
	std::string result;
	size_t width = 0;
	for (size_t i = 0; i < s.size();) {
		unsigned char c = s[i];
		size_t len = 1;
		if ((c & 0x80) == 0) len = 1;
		else if ((c & 0xE0) == 0xC0) len = 2;
		else if ((c & 0xF0) == 0xE0) len = 3;
		else if ((c & 0xF8) == 0xF0) len = 4;
		else len = 1;
		if (width + 1 > max_width) break;
		result += s.substr(i, len);
		width++;
		i += len;
	}
	return result;
}

// ==================== 控制台绘图辅助 ====================
HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);

void setCursorVisible(bool visible) {
	CONSOLE_CURSOR_INFO info;
	GetConsoleCursorInfo(hConsole, &info);
	info.bVisible = visible;
	SetConsoleCursorInfo(hConsole, &info);
}

void gotoxy(int x, int y) {
	COORD coord = { (SHORT)x, (SHORT)y };
	SetConsoleCursorPosition(hConsole, coord);
}

void setColor(WORD fgColor) {
	SetConsoleTextAttribute(hConsole, fgColor);
}

void drawHLine(int x, int y, int len, wchar_t ch = L'─') {
	gotoxy(x, y);
	std::wstring line(len, ch);
	DWORD written;
	WriteConsoleW(hConsole, line.c_str(), len, &written, nullptr);
}

void drawVLine(int x, int y, int len, wchar_t ch = L'│') {
	for (int i = 0; i < len; ++i) {
		gotoxy(x, y + i);
		WriteConsoleW(hConsole, &ch, 1, nullptr, nullptr);
	}
}

void drawBox(int x, int y, int w, int h) {
	gotoxy(x, y);     WriteConsoleW(hConsole, L"┌", 1, nullptr, nullptr);
	gotoxy(x + w - 1, y); WriteConsoleW(hConsole, L"┐", 1, nullptr, nullptr);
	gotoxy(x, y + h - 1); WriteConsoleW(hConsole, L"└", 1, nullptr, nullptr);
	gotoxy(x + w - 1, y + h - 1); WriteConsoleW(hConsole, L"┘", 1, nullptr, nullptr);
	drawHLine(x + 1, y, w - 2, L'─');
	drawHLine(x + 1, y + h - 1, w - 2, L'─');
	drawVLine(x, y + 1, h - 2, L'│');
	drawVLine(x + w - 1, y + 1, h - 2, L'│');
}

// ==================== 面板结构 ====================
struct Panel {
	fs::path cwd;
	std::vector<fs::directory_entry> items;
	size_t cursor = 0;
	size_t scroll = 0;
	bool active = false;
	int x, y, w, h;
};

void panel_refresh(Panel& p) {
	p.items = list_dir(p.cwd);
	p.cursor = 0;
	p.scroll = 0;
}

void panel_draw(const Panel& p) {
	WORD borderColor = p.active ? (FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY) : (FOREGROUND_BLUE | FOREGROUND_GREEN);
	setColor(borderColor);
	drawBox(p.x, p.y, p.w, p.h);
	
	std::string title = p.cwd.string();
	size_t maxTitleLen = (p.w - 4);
	if (title.size() > maxTitleLen) title = "..." + title.substr(title.size() - maxTitleLen + 3);
	std::wstring wtitle = L" " + utf8_to_wstring(title) + L" ";
	gotoxy(p.x + 1, p.y);
	setColor(p.active ? (FOREGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE) : (FOREGROUND_BLUE | FOREGROUND_GREEN));
	DWORD written;
	WriteConsoleW(hConsole, wtitle.c_str(), (DWORD)wtitle.size(), &written, nullptr);
	
	size_t visibleRows = p.h - 2;
	for (size_t i = 0; i < visibleRows; ++i) {
		size_t idx = p.scroll + i;
		if (idx >= p.items.size()) break;
		
		bool isDir = p.items[idx].is_directory();
		std::string name = p.items[idx].path().filename().string();
		if (isDir) name += "/";
		size_t innerWidth = p.w - 3;
		name = truncate_utf8(name, innerWidth);
		std::wstring wname = utf8_to_wstring(name);
		
		gotoxy(p.x + 1, p.y + 1 + i);
		if (idx == p.cursor && p.active) {
			setColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | BACKGROUND_BLUE | BACKGROUND_INTENSITY);
			std::wstring padded = L" " + wname + std::wstring(innerWidth - wname.size(), L' ') + L" ";
			WriteConsoleW(hConsole, padded.c_str(), (DWORD)padded.size(), &written, nullptr);
		} else {
			setColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
			std::wstring padded = L" " + wname;
			std::wstring clear(innerWidth - wname.size() + 1, L' ');
			WriteConsoleW(hConsole, padded.c_str(), (DWORD)padded.size(), &written, nullptr);
			WriteConsoleW(hConsole, clear.c_str(), (DWORD)clear.size(), &written, nullptr);
		}
	}
}

void panel_adjust_scroll(Panel& p) {
	size_t visible = p.h - 2;
	if (p.cursor < p.scroll) p.scroll = p.cursor;
	else if (p.cursor >= p.scroll + visible) p.scroll = p.cursor - visible + 1;
	if (p.scroll + visible > p.items.size() && p.items.size() > visible)
		p.scroll = p.items.size() - visible;
}

void panel_enter(Panel& p) {
	if (p.cursor < p.items.size() && p.items[p.cursor].is_directory()) {
		p.cwd = p.items[p.cursor].path();
		panel_refresh(p);
	}
}

void panel_go_up(Panel& p) {
	if (p.cwd.has_parent_path()) {
		fs::path parent = p.cwd.parent_path();
		std::string currentName = p.cwd.filename().string();
		p.cwd = parent;
		panel_refresh(p);
		for (size_t i = 0; i < p.items.size(); ++i) {
			if (p.items[i].path().filename() == currentName) {
				p.cursor = i;
				panel_adjust_scroll(p);
				break;
			}
		}
	}
}

// ==================== 全局状态 ====================
Panel leftPanel, rightPanel;
Panel* activePanel = &leftPanel;

Panel* lastClickedPanel = nullptr;
size_t lastClickedIndex = (size_t)-1;

std::vector<fs::path> clipboard;
bool clipboardIsCut = false;

int termRows, termCols;

void init_panels() {
	CONSOLE_SCREEN_BUFFER_INFO csbi;
	GetConsoleScreenBufferInfo(hConsole, &csbi);
	termRows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
	termCols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
	
	leftPanel.cwd = fs::current_path();
	panel_refresh(leftPanel);
	leftPanel.active = true;
	
	rightPanel.cwd = fs::current_path();
	panel_refresh(rightPanel);
	rightPanel.active = false;
	
	int panelWidth = (termCols - 3) / 2;
	leftPanel.x = 1;
	leftPanel.y = 1;
	leftPanel.w = panelWidth;
	leftPanel.h = termRows - 2;
	
	rightPanel.x = leftPanel.x + panelWidth + 1;
	rightPanel.y = 1;
	rightPanel.w = termCols - rightPanel.x - 1;
	rightPanel.h = termRows - 2;
	
	panel_adjust_scroll(leftPanel);
	panel_adjust_scroll(rightPanel);
}

// ==================== 输入对话框（支持 Unicode 输入） ====================
std::wstring input_dialog(const std::wstring& prompt) {
	int inputY = termRows - 2;
	gotoxy(0, inputY);
	setColor(BACKGROUND_BLUE | BACKGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
	std::wstring fill(termCols, L' ');
	DWORD written;
	WriteConsoleW(hConsole, fill.c_str(), termCols, &written, nullptr);
	
	gotoxy(1, inputY);
	std::wstring fullPrompt = prompt + L": ";
	WriteConsoleW(hConsole, fullPrompt.c_str(), fullPrompt.size(), &written, nullptr);
	
	setCursorVisible(true);
	std::wstring input;
	int startX = 1 + (int)fullPrompt.size();
	int maxInputLen = termCols - startX - 1;
	while (true) {
		gotoxy(startX + (int)input.size(), inputY);
		INPUT_RECORD ir;
		DWORD read;
		ReadConsoleInput(hInput, &ir, 1, &read);
		if (ir.EventType == KEY_EVENT && ir.Event.KeyEvent.bKeyDown) {
			WORD vk = ir.Event.KeyEvent.wVirtualKeyCode;
			wchar_t ch = ir.Event.KeyEvent.uChar.UnicodeChar;
			
			if (vk == VK_RETURN) break;
			else if (vk == VK_BACK) {
				if (!input.empty()) {
					input.pop_back();
					gotoxy(startX + (int)input.size(), inputY);
					WriteConsoleW(hConsole, L" ", 1, &written, nullptr);
				}
			}
			// 接收所有可打印 Unicode 字符（包括中文等）
			else if (ch >= L' ' && (int)input.size() < maxInputLen) {
				input += ch;
				WriteConsoleW(hConsole, &ch, 1, &written, nullptr);
			}
		}
	}
	setCursorVisible(false);
	return input;
}

// ==================== 消息显示 ====================
void show_message(const std::wstring& msg) {
	int msgY = termRows - 2;
	gotoxy(0, msgY);
	setColor(BACKGROUND_BLUE | BACKGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
	std::wstring fill(termCols, L' ');
	DWORD written;
	WriteConsoleW(hConsole, fill.c_str(), termCols, &written, nullptr);
	gotoxy(1, msgY);
	WriteConsoleW(hConsole, msg.c_str(), msg.size(), &written, nullptr);
	HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
	while (true) {
		INPUT_RECORD ir;
		DWORD read;
		ReadConsoleInput(hIn, &ir, 1, &read);
		if (ir.EventType == KEY_EVENT && ir.Event.KeyEvent.bKeyDown) break;
	}
}

// ==================== 文件操作实现 ====================
void open_file(const fs::path& path) {
	if (!fs::exists(path)) return;
	if (fs::is_directory(path)) {
		activePanel->cwd = path;
		panel_refresh(*activePanel);
	} else {
		ShellExecuteW(NULL, L"open", path.wstring().c_str(), NULL, NULL, SW_SHOWNORMAL);
	}
}

void delete_file(Panel& panel) {
	if (panel.cursor >= panel.items.size()) return;
	fs::path target = panel.items[panel.cursor].path();
	std::wstring msg = L"Delete " + target.filename().wstring() + L" ? (y/n)";
	std::wstring answer = input_dialog(msg);
	if (answer == L"y" || answer == L"Y") {
		std::error_code ec;
		fs::remove_all(target, ec);
		if (ec) {
			show_message(L"Error: " + utf8_to_wstring(ec.message()));
		}
		panel_refresh(panel);
	}
}

void rename_file(Panel& panel) {
	if (panel.cursor >= panel.items.size()) return;
	fs::path oldPath = panel.items[panel.cursor].path();
	std::wstring newName = input_dialog(L"New name for " + oldPath.filename().wstring());
	if (newName.empty()) return;
	fs::path newPath = oldPath.parent_path() / newName;
	std::error_code ec;
	fs::rename(oldPath, newPath, ec);
	if (ec) {
		show_message(L"Rename failed: " + utf8_to_wstring(ec.message()));
	}
	panel_refresh(panel);
}

void copy_to_clipboard(Panel& panel, bool cut) {
	if (panel.cursor >= panel.items.size()) return;
	clipboard.clear();
	clipboard.push_back(panel.items[panel.cursor].path());
	clipboardIsCut = cut;
	std::wstring action = cut ? L"move" : L"copy";
	show_message(L"File marked for " + action + L": " + clipboard[0].filename().wstring());
}

void paste_from_clipboard(Panel& panel) {
	if (clipboard.empty()) {
		show_message(L"Clipboard is empty.");
		return;
	}
	fs::path destDir = panel.cwd;
	std::error_code ec;
	for (auto& src : clipboard) {
		fs::path dest = destDir / src.filename();
		if (clipboardIsCut) {
			fs::rename(src, dest, ec);
		} else {
			fs::copy(src, dest, fs::copy_options::recursive, ec);
		}
		if (ec) {
			show_message(L"Operation failed: " + utf8_to_wstring(ec.message()));
			break;
		}
	}
	if (!ec) {
		clipboard.clear();
		clipboardIsCut = false;
		panel_refresh(panel);
		show_message(L"Paste completed.");
	}
}

void new_directory(Panel& panel) {
	std::wstring dirName = input_dialog(L"New directory name");
	if (dirName.empty()) return;
	fs::path newDir = panel.cwd / dirName;
	std::error_code ec;
	fs::create_directory(newDir, ec);
	if (ec) {
		show_message(L"Cannot create directory: " + utf8_to_wstring(ec.message()));
	}
	panel_refresh(panel);
}

void refresh_panel(Panel& panel) {
	panel_refresh(panel);
}

// -------------------- 路径跳转 --------------------
void goto_path(Panel& panel) {
	std::wstring input = input_dialog(L"Go to path (absolute or relative)");
	if (input.empty()) return;
	std::string pathStr = wstring_to_utf8(input);
	fs::path targetPath;
	if (fs::path(pathStr).is_absolute()) {
		targetPath = fs::path(pathStr);
	} else {
		targetPath = panel.cwd / pathStr;
	}
	std::error_code ec;
	targetPath = fs::canonical(targetPath, ec);
	if (ec || !fs::is_directory(targetPath)) {
		show_message(L"Invalid directory: " + input);
		return;
	}
	panel.cwd = targetPath;
	panel_refresh(panel);
}

// ==================== 重绘界面 ====================
void redraw() {
	CONSOLE_SCREEN_BUFFER_INFO csbi;
	GetConsoleScreenBufferInfo(hConsole, &csbi);
	DWORD written;
	FillConsoleOutputCharacterA(hConsole, ' ', csbi.dwSize.X * csbi.dwSize.Y, {0, 0}, &written);
	FillConsoleOutputAttribute(hConsole, csbi.wAttributes, csbi.dwSize.X * csbi.dwSize.Y, {0, 0}, &written);
	SetConsoleCursorPosition(hConsole, {0, 0});
	
	panel_draw(leftPanel);
	panel_draw(rightPanel);
	
	setColor(BACKGROUND_BLUE | BACKGROUND_INTENSITY | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
	std::wstring status1 = L"n:Rename F3:Open F5:Copy F6:Move F7:Mkdir F8:Delete F9:Paste Ctrl+G:Goto Ctrl+R:Refresh q:Quit";
	gotoxy(0, termRows - 2);
	std::wstring fill(termCols, L' ');
	WriteConsoleW(hConsole, fill.c_str(), termCols, &written, nullptr);
	gotoxy(1, termRows - 2);
	WriteConsoleW(hConsole, status1.c_str(), (DWORD)status1.size(), &written, nullptr);
	
	setColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
	std::wstring status2;
	if (!clipboard.empty()) {
		std::string mode = clipboardIsCut ? "Cut" : "Copy";
		status2 = utf8_to_wstring("Clipboard (" + mode + "): " + clipboard[0].filename().string());
	} else {
		status2 = L"Left: " + leftPanel.cwd.wstring() + L"  |  Right: " + rightPanel.cwd.wstring();
	}
	gotoxy(1, termRows - 1);
	WriteConsoleW(hConsole, status2.c_str(), (DWORD)status2.size(), &written, nullptr);
}

// ==================== 输入处理 ====================
void handle_mouse(MOUSE_EVENT_RECORD mer) {
	if (!(mer.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) return;
	int mx = mer.dwMousePosition.X;
	int my = mer.dwMousePosition.Y;
	
	Panel* target = nullptr;
	int rel_y = -1;
	if (my >= leftPanel.y && my < leftPanel.y + leftPanel.h && mx >= leftPanel.x && mx < leftPanel.x + leftPanel.w) {
		target = &leftPanel;
		rel_y = my - leftPanel.y - 1;
	} else if (my >= rightPanel.y && my < rightPanel.y + rightPanel.h && mx >= rightPanel.x && mx < rightPanel.x + rightPanel.w) {
		target = &rightPanel;
		rel_y = my - rightPanel.y - 1;
	}
	if (target == nullptr || rel_y < 0) return;
	
	size_t idx = target->scroll + rel_y;
	if (idx >= target->items.size()) return;
	
	if (activePanel != target) {
		activePanel->active = false;
		activePanel = target;
		activePanel->active = true;
		lastClickedPanel = nullptr;
	}
	
	if (lastClickedPanel == target && lastClickedIndex == idx) {
		open_file(target->items[idx].path());
		lastClickedPanel = nullptr;
		lastClickedIndex = (size_t)-1;
	} else {
		target->cursor = idx;
		panel_adjust_scroll(*target);
		lastClickedPanel = target;
		lastClickedIndex = idx;
	}
}

void handle_keyboard(WORD keycode, DWORD controlKeyState) {
	bool ctrlPressed = (controlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
	switch (keycode) {
	case VK_UP:
		if (activePanel->cursor > 0) {
			activePanel->cursor--;
			panel_adjust_scroll(*activePanel);
			lastClickedPanel = nullptr;
		}
		break;
	case VK_DOWN:
		if (activePanel->cursor + 1 < activePanel->items.size()) {
			activePanel->cursor++;
			panel_adjust_scroll(*activePanel);
			lastClickedPanel = nullptr;
		}
		break;
	case VK_RETURN:
		if (activePanel->cursor < activePanel->items.size()) {
			open_file(activePanel->items[activePanel->cursor].path());
		}
		lastClickedPanel = nullptr;
		break;
	case VK_BACK:
	case VK_LEFT:
		panel_go_up(*activePanel);
		lastClickedPanel = nullptr;
		break;
	case VK_TAB:
		activePanel->active = false;
		activePanel = (activePanel == &leftPanel) ? &rightPanel : &leftPanel;
		activePanel->active = true;
		lastClickedPanel = nullptr;
		break;
	case 'N': case 'n':
		rename_file(*activePanel);
		lastClickedPanel = nullptr;
		break;
	case VK_F3:
		if (activePanel->cursor < activePanel->items.size()) {
			open_file(activePanel->items[activePanel->cursor].path());
		}
		break;
	case VK_F5:
		copy_to_clipboard(*activePanel, false);
		break;
	case VK_F6:
		copy_to_clipboard(*activePanel, true);
		break;
	case VK_F7:
		new_directory(*activePanel);
		break;
	case VK_F8:
	case VK_DELETE:
		delete_file(*activePanel);
		break;
	case VK_F9:
		paste_from_clipboard(*activePanel);
		break;
	case 'G':
		if (ctrlPressed) {
			goto_path(*activePanel);
			lastClickedPanel = nullptr;
		}
		break;
	case 'R':
		if (ctrlPressed) {
			refresh_panel(*activePanel);
		}
		break;
	default:
		break;
	}
}

void resize_handler() {
	CONSOLE_SCREEN_BUFFER_INFO csbi;
	GetConsoleScreenBufferInfo(hConsole, &csbi);
	termRows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
	termCols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
	
	int panelWidth = (termCols - 3) / 2;
	leftPanel.x = 1;
	leftPanel.y = 1;
	leftPanel.w = panelWidth;
	leftPanel.h = termRows - 2;
	
	rightPanel.x = leftPanel.x + panelWidth + 1;
	rightPanel.y = 1;
	rightPanel.w = termCols - rightPanel.x - 1;
	rightPanel.h = termRows - 2;
	
	panel_adjust_scroll(leftPanel);
	panel_adjust_scroll(rightPanel);
	lastClickedPanel = nullptr;
}

// ==================== 主程序 ====================
int main() {
	SetConsoleTitle("Simplesoft-file manager V1.0");
	SetConsoleOutputCP(CP_UTF8);
	SetConsoleCP(CP_UTF8);
	
	DWORD prevMode;
	GetConsoleMode(hConsole, &prevMode);
	SetConsoleMode(hConsole, ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS | (prevMode & ~ENABLE_QUICK_EDIT_MODE));
	
	setCursorVisible(false);
	init_panels();
	
	bool quit = false;
	while (!quit) {
		redraw();
		INPUT_RECORD ir;
		DWORD read;
		ReadConsoleInput(hInput, &ir, 1, &read);
		
		switch (ir.EventType) {
		case KEY_EVENT:
			if (ir.Event.KeyEvent.bKeyDown) {
				WORD vk = ir.Event.KeyEvent.wVirtualKeyCode;
				if (vk == 'Q' || vk == 'q' || vk == VK_ESCAPE) {
					quit = true;
				} else {
					handle_keyboard(vk, ir.Event.KeyEvent.dwControlKeyState);
				}
			}
			break;
		case MOUSE_EVENT:
			handle_mouse(ir.Event.MouseEvent);
			break;
		case WINDOW_BUFFER_SIZE_EVENT:
			resize_handler();
			break;
		}
	}
	
	SetConsoleMode(hConsole, prevMode);
	setCursorVisible(true);
	system("cls");
	return 0;
}
