// Core.h defines its own inplace operator new; keep MSVC's vcruntime_new from
// declaring a conflicting placement new when standard headers pull in <new>.
#define __PLACEMENT_NEW_INLINE
#include "Core.h"

#if HAS_UI && _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

#pragma comment(lib, "ws2_32.lib")

#include <SDL2/SDL.h>
#include <GL/gl.h>
#include "imgui.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "UIAutomation.h"
#include "GlWindow.h"
#include "UIManager.h"
#include "UIStartup.h"
#include "UIPackageBrowser.h"
#include "UIModals.h"
#include "GameDatabase.h"

namespace UIAutomation
{
namespace
{

struct AutomationRequest
{
	std::string op;
	std::map<std::string, std::string> params;
	std::mutex mutex;
	std::condition_variable cv;
	bool done = false;
	std::string response;
};

static bool gInitialized = false;
static std::atomic<bool> gRunning(false);
static SOCKET gListenSocket = INVALID_SOCKET;
static std::thread gServerThread;
static unsigned short gPort = 0;
static unsigned long gPid = 0;
static std::string gToken;
static std::string gExePath;
static std::string gDiscoveryFile;

static std::mutex gQueueMutex;
static std::deque<std::shared_ptr<AutomationRequest> > gQueue;

// Screenshot request waiting for the next rendered frame (main thread only).
static std::shared_ptr<AutomationRequest> gPendingScreenshot;

static std::vector<std::string> gScreens;

// In-app log ring
static std::mutex gLogRingMutex;
static std::deque<std::pair<long long, std::string> > gLogLines;
static std::string gLogPartial;
static long long gLogNextId = 1;
static size_t gLogBytes = 0;
static const size_t MAX_LOG_LINES = 2000;
static const size_t MAX_LOG_BYTES = 2 * 1024 * 1024;
static const size_t MAX_LOG_PARTIAL = 64 * 1024;

static std::string JsonEscape(const std::string& s)
{
	std::string out;
	out.reserve(s.size() + 8);
	for (size_t i = 0; i < s.size(); i++)
	{
		unsigned char c = (unsigned char)s[i];
		switch (c)
		{
		case '"':  out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (c < 0x20)
			{
				char tmp[8];
				snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned int)c);
				out += tmp;
			}
			else
			{
				out += (char)c;
			}
			break;
		}
	}
	return out;
}

static std::string JsonString(const std::string& s)
{
	return "\"" + JsonEscape(s) + "\"";
}

static std::string JsonBool(bool v)
{
	return v ? "true" : "false";
}

static std::string Base64Encode(const unsigned char* data, size_t len)
{
	static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	out.reserve(((len + 2) / 3) * 4);
	for (size_t i = 0; i < len; i += 3)
	{
		unsigned int n = (unsigned int)data[i] << 16;
		if (i + 1 < len) n |= (unsigned int)data[i + 1] << 8;
		if (i + 2 < len) n |= (unsigned int)data[i + 2];
		out += table[(n >> 18) & 63];
		out += table[(n >> 12) & 63];
		out += (i + 1 < len) ? table[(n >> 6) & 63] : '=';
		out += (i + 2 < len) ? table[n & 63] : '=';
	}
	return out;
}

static std::string WideToUtf8(const wchar_t* w)
{
	if (!w) return "";
	int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
	if (len <= 0) return "";
	std::string out((size_t)(len - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], len, NULL, NULL);
	return out;
}

static std::string GetExePath()
{
	wchar_t buf[32768];
	DWORD len = GetModuleFileNameW(NULL, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
	if (len == 0 || len >= sizeof(buf) / sizeof(buf[0])) return "";
	buf[len] = 0;
	return WideToUtf8(buf);
}

static std::string DirName(const std::string& path)
{
	size_t pos = path.find_last_of("\\/");
	if (pos == std::string::npos) return ".";
	return path.substr(0, pos);
}

static std::string GenerateToken()
{
	unsigned long long seed = GetTickCount64() ^ ((unsigned long long)GetCurrentProcessId() << 32);
	LARGE_INTEGER qpc;
	if (QueryPerformanceCounter(&qpc)) seed ^= (unsigned long long)qpc.QuadPart;
	std::mt19937_64 rng(seed);
	char buf[33];
	snprintf(buf, sizeof(buf), "%08x%08x%08x%08x",
		(unsigned int)(rng() & 0xffffffffu),
		(unsigned int)(rng() & 0xffffffffu),
		(unsigned int)(rng() & 0xffffffffu),
		(unsigned int)(rng() & 0xffffffffu));
	buf[32] = 0;
	return std::string(buf);
}

static std::string BuildDiscoveryJson()
{
	std::string out = "{";
	out += "\"pid\":" + std::to_string((unsigned long)GetCurrentProcessId()) + ",";
	out += "\"port\":" + std::to_string((unsigned int)gPort) + ",";
	out += "\"token\":" + JsonString(gToken) + ",";
	out += "\"exe\":" + JsonString(gExePath) + ",";
	out += "\"args\":[";
#ifdef _MSC_VER
	for (int i = 1; i < __argc; i++)
	{
		if (i > 1) out += ",";
		out += JsonString(__argv && __argv[i] ? __argv[i] : "");
	}
#endif
	out += "],";
	long long started = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	out += "\"started\":" + std::to_string(started);
	out += "}";
	return out;
}

static bool WriteDiscovery()
{
	std::string json = BuildDiscoveryJson();
	std::string tmp = gDiscoveryFile + ".tmp";
	FILE* f = fopen(tmp.c_str(), "wb");
	if (!f) return false;
	bool ok = fwrite(json.data(), 1, json.size(), f) == json.size();
	fclose(f);
	if (!ok)
	{
		DeleteFileA(tmp.c_str());
		return false;
	}
	if (!MoveFileExA(tmp.c_str(), gDiscoveryFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileA(tmp.c_str());
		return false;
	}
	return true;
}

static void RemoveDiscoveryIfOwned()
{
	if (gDiscoveryFile.empty()) return;
	FILE* f = fopen(gDiscoveryFile.c_str(), "rb");
	if (!f) return;
	char buf[4096];
	size_t len = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[len] = 0;
	const char* p = strstr(buf, "\"pid\":");
	if (!p) return;
	int pid = atoi(p + 6);
	if (pid == (int)GetCurrentProcessId())
	{
		DeleteFileA(gDiscoveryFile.c_str());
	}
}

static void LogSink(const char* text, int len)
{
	if (!text || len <= 0) return;
	std::lock_guard<std::mutex> lock(gLogRingMutex);
	gLogPartial.append(text, (size_t)len);
	size_t pos;
	while ((pos = gLogPartial.find('\n')) != std::string::npos)
	{
		std::string line = gLogPartial.substr(0, pos);
		if (!line.empty() && line.back() == '\r') line.pop_back();
		gLogPartial.erase(0, pos + 1);
		gLogLines.push_back(std::make_pair(gLogNextId++, line));
		gLogBytes += line.size();
	}
	if (gLogPartial.size() > MAX_LOG_PARTIAL)
	{
		std::string line = gLogPartial.substr(0, MAX_LOG_PARTIAL);
		gLogPartial.erase(0, MAX_LOG_PARTIAL);
		gLogLines.push_back(std::make_pair(gLogNextId++, line));
		gLogBytes += line.size();
	}
	while (gLogLines.size() > MAX_LOG_LINES || gLogBytes > MAX_LOG_BYTES)
	{
		if (gLogLines.empty()) break;
		gLogBytes -= gLogLines.front().second.size();
		gLogLines.pop_front();
	}
}

static std::string UrlDecode(const std::string& s)
{
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); i++)
	{
		char c = s[i];
		if (c == '+')
		{
			out += ' ';
		}
		else if (c == '%' && i + 2 < s.size())
		{
			auto hex = [](char h) -> int
			{
				if (h >= '0' && h <= '9') return h - '0';
				if (h >= 'a' && h <= 'f') return h - 'a' + 10;
				if (h >= 'A' && h <= 'F') return h - 'A' + 10;
				return -1;
			};
			int hi = hex(s[i + 1]);
			int lo = hex(s[i + 2]);
			if (hi >= 0 && lo >= 0)
			{
				out += (char)((hi << 4) | lo);
				i += 2;
			}
			else
			{
				out += c;
			}
		}
		else
		{
			out += c;
		}
	}
	return out;
}

static std::map<std::string, std::string> ParseForm(const std::string& body)
{
	std::map<std::string, std::string> params;
	size_t start = 0;
	while (start <= body.size())
	{
		size_t amp = body.find('&', start);
		std::string piece = (amp == std::string::npos) ? body.substr(start) : body.substr(start, amp - start);
		if (!piece.empty())
		{
			size_t eq = piece.find('=');
			std::string key = UrlDecode(eq == std::string::npos ? piece : piece.substr(0, eq));
			std::string val = UrlDecode(eq == std::string::npos ? "" : piece.substr(eq + 1));
			params[key] = val;
		}
		if (amp == std::string::npos) break;
		start = amp + 1;
	}
	return params;
}

static bool GetParamBool(const std::map<std::string, std::string>& params, const char* key, bool def = false)
{
	auto it = params.find(key);
	if (it == params.end()) return def;
	const std::string& v = it->second;
	if (v == "1" || v == "true" || v == "TRUE" || v == "True" || v == "on") return true;
	if (v == "0" || v == "false" || v == "FALSE" || v == "False" || v == "off" || v.empty()) return false;
	return def;
}

static int GetParamInt(const std::map<std::string, std::string>& params, const char* key, int def)
{
	auto it = params.find(key);
	if (it == params.end() || it->second.empty()) return def;
	return atoi(it->second.c_str());
}

static long long GetParamLongLong(const std::map<std::string, std::string>& params, const char* key, long long def)
{
	auto it = params.find(key);
	if (it == params.end() || it->second.empty()) return def;
	return atoll(it->second.c_str());
}

static bool SendAll(SOCKET s, const char* data, size_t len)
{
	size_t sent = 0;
	while (sent < len)
	{
		int n = send(s, data + sent, (int)(len - sent), 0);
		if (n <= 0) return false;
		sent += (size_t)n;
	}
	return true;
}

static void SendHttpResponse(SOCKET client, const char* status, const std::string& body)
{
	char head[512];
	int hlen = snprintf(head, sizeof(head),
		"HTTP/1.1 %s\r\nContent-Type: application/json\r\nContent-Length: %llu\r\nConnection: close\r\n\r\n",
		status, (unsigned long long)body.size());
	if (hlen <= 0) return;
	SendAll(client, head, (size_t)hlen);
	SendAll(client, body.data(), body.size());
}

static std::string ErrorBody(const std::string& message)
{
	return "{\"ok\":false,\"error\":" + JsonString(message) + "}";
}

static std::string LowerTrim(const std::string& s)
{
	size_t a = 0, b = s.size();
	while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
	std::string out = s.substr(a, b - a);
	for (size_t i = 0; i < out.size(); i++)
	{
		char c = out[i];
		if (c >= 'A' && c <= 'Z') out[i] = (char)(c - 'A' + 'a');
	}
	return out;
}

static std::string HandleLogs(const std::map<std::string, std::string>& params)
{
	int tail = GetParamInt(params, "tail", 200);
	if (tail < 1) tail = 1;
	long long since = GetParamLongLong(params, "since", -1);
	bool clear = GetParamBool(params, "clear", false);
	std::vector<std::string> lines;
	long long nextId = 0;
	{
		std::lock_guard<std::mutex> lock(gLogRingMutex);
		nextId = gLogNextId;
		for (size_t i = 0; i < gLogLines.size(); i++)
		{
			if (since >= 0 && gLogLines[i].first <= since) continue;
			lines.push_back(gLogLines[i].second);
		}
		if ((int)lines.size() > tail)
		{
			lines.erase(lines.begin(), lines.end() - tail);
		}
		if (clear)
		{
			gLogLines.clear();
			gLogPartial.clear();
			gLogBytes = 0;
		}
	}
	std::string out = "{\"lines\":[";
	for (size_t i = 0; i < lines.size(); i++)
	{
		if (i) out += ",";
		out += JsonString(lines[i]);
	}
	out += "],\"next_id\":" + std::to_string(nextId) + ",\"cleared\":" + JsonBool(clear) + "}";
	return out;
}

static void CompleteOk(const std::shared_ptr<AutomationRequest>& req, const std::string& resultJson);
static void CompleteError(const std::shared_ptr<AutomationRequest>& req, const std::string& message);

// ---------------------------------------------------------------------------
// Synthetic ImGui input scripts (frame-stepped, never touches OS mouse/keys)
// ---------------------------------------------------------------------------

struct InputStep
{
	enum EType
	{
		MOUSE_POS,
		MOUSE_BUTTON,
		MOUSE_WHEEL,
		MODS,
		TEXT,
		KEY,
	};
	EType type = MOUSE_POS;
	float x = 0, y = 0, dx = 0, dy = 0;
	int button = 0;
	bool down = false;
	bool mods[4] = { false, false, false, false }; // ctrl, shift, alt, super
	std::string text;
	int key = 0; // ImGuiKey
};

struct InputScript
{
	std::vector<InputStep> steps;
	size_t nextStep = 0;
	bool finished = false;
	std::shared_ptr<AutomationRequest> req;
};

static std::deque<InputScript> gInputScripts;
static bool gPointerActive = false;
static float gSynthMouseX = 0, gSynthMouseY = 0;
static bool gSynthButtons[3] = { false, false, false };
static bool gButtonsSent[3] = { false, false, false };
static bool gSynthMods[4] = { false, false, false, false };
static bool gModsSent[4] = { false, false, false, false };
static int gImguiClickCount = 0;
static int gImguiLastClickFrame = -1;

static bool GetParamFloat(const std::map<std::string, std::string>& params, const char* key, float& out)
{
	auto it = params.find(key);
	if (it == params.end() || it->second.empty()) return false;
	char* endPtr = NULL;
	double v = strtod(it->second.c_str(), &endPtr);
	if (endPtr == it->second.c_str() || (endPtr && *endPtr != 0)) return false;
	out = (float)v;
	return true;
}

static bool GetParamIntChecked(const std::map<std::string, std::string>& params, const char* key, int& out)
{
	auto it = params.find(key);
	if (it == params.end() || it->second.empty()) return false;
	char* endPtr = NULL;
	long v = strtol(it->second.c_str(), &endPtr, 10);
	if (endPtr == it->second.c_str() || (endPtr && *endPtr != 0)) return false;
	out = (int)v;
	return true;
}

static bool ParseModsString(const std::string& s, bool mods[4])
{
	for (int i = 0; i < 4; i++) mods[i] = false;
	if (s.empty()) return true;
	size_t pos = 0;
	while (pos <= s.size())
	{
		size_t comma = s.find(',', pos);
		std::string token = LowerTrim((comma == std::string::npos) ? s.substr(pos) : s.substr(pos, comma - pos));
		if (token == "ctrl" || token == "control") mods[0] = true;
		else if (token == "shift") mods[1] = true;
		else if (token == "alt") mods[2] = true;
		else if (token == "super" || token == "win" || token == "cmd") mods[3] = true;
		else if (!token.empty()) return false;
		if (comma == std::string::npos) break;
		pos = comma + 1;
	}
	return true;
}

static int ParseImGuiKeyToken(const std::string& token)
{
	if (token.size() == 1)
	{
		char c = token[0];
		if (c >= 'a' && c <= 'z') return (int)ImGuiKey_A + (c - 'a');
		if (c >= '0' && c <= '9') return (int)ImGuiKey_0 + (c - '0');
	}
	if (token == "enter" || token == "return") return (int)ImGuiKey_Enter;
	if (token == "escape" || token == "esc") return (int)ImGuiKey_Escape;
	if (token == "tab") return (int)ImGuiKey_Tab;
	if (token == "backspace") return (int)ImGuiKey_Backspace;
	if (token == "delete" || token == "del") return (int)ImGuiKey_Delete;
	if (token == "space") return (int)ImGuiKey_Space;
	if (token == "left") return (int)ImGuiKey_LeftArrow;
	if (token == "right") return (int)ImGuiKey_RightArrow;
	if (token == "up") return (int)ImGuiKey_UpArrow;
	if (token == "down") return (int)ImGuiKey_DownArrow;
	if (token == "home") return (int)ImGuiKey_Home;
	if (token == "end") return (int)ImGuiKey_End;
	if (token == "pageup" || token == "page_up") return (int)ImGuiKey_PageUp;
	if (token == "pagedown" || token == "page_down") return (int)ImGuiKey_PageDown;
	if (token == "insert" || token == "ins") return (int)ImGuiKey_Insert;
	if (token.size() >= 2 && token[0] == 'f')
	{
		int n = atoi(token.c_str() + 1);
		if (n >= 1 && n <= 12) return (int)ImGuiKey_F1 + (n - 1);
	}
	return 0;
}

static bool ParseImGuiKeyCombo(const std::string& combo, int& outKey, bool mods[4])
{
	for (int i = 0; i < 4; i++) mods[i] = false;
	std::vector<std::string> tokens;
	size_t pos = 0;
	while (pos <= combo.size())
	{
		size_t plus = combo.find('+', pos);
		std::string token = LowerTrim((plus == std::string::npos) ? combo.substr(pos) : combo.substr(pos, plus - pos));
		if (!token.empty()) tokens.push_back(token);
		if (plus == std::string::npos) break;
		pos = plus + 1;
	}
	if (tokens.empty()) return false;
	for (size_t i = 0; i + 1 < tokens.size(); i++)
	{
		const std::string& t = tokens[i];
		if (t == "ctrl" || t == "control") mods[0] = true;
		else if (t == "shift") mods[1] = true;
		else if (t == "alt") mods[2] = true;
		else if (t == "super" || t == "win" || t == "cmd") mods[3] = true;
		else return false;
	}
	outKey = ParseImGuiKeyToken(tokens.back());
	return outKey != 0;
}

static std::vector<std::string> SplitUtf8Chunks(const std::string& text, size_t maxChars)
{
	std::vector<std::string> chunks;
	std::string current;
	size_t chars = 0;
	for (size_t i = 0; i < text.size(); i++)
	{
		unsigned char c = (unsigned char)text[i];
		bool startsChar = (c & 0xC0) != 0x80;
		if (startsChar && chars >= maxChars)
		{
			chunks.push_back(current);
			current.clear();
			chars = 0;
		}
		current += (char)c;
		if (startsChar) chars++;
	}
	if (!current.empty() || chunks.empty()) chunks.push_back(current);
	return chunks;
}

static bool IsAnyMod(const bool mods[4])
{
	return mods[0] || mods[1] || mods[2] || mods[3];
}

static void MakeModsStep(std::vector<InputStep>& steps, const bool mods[4])
{
	InputStep s;
	s.type = InputStep::MODS;
	for (int i = 0; i < 4; i++) s.mods[i] = mods[i];
	steps.push_back(s);
}

static InputStep MakeMousePosStep(float x, float y)
{
	InputStep s;
	s.type = InputStep::MOUSE_POS;
	s.x = x; s.y = y;
	return s;
}

static InputStep MakeMouseButtonStep(int button, bool down)
{
	InputStep s;
	s.type = InputStep::MOUSE_BUTTON;
	s.button = button;
	s.down = down;
	return s;
}

static void PushInputScript(const std::shared_ptr<AutomationRequest>& req, std::vector<InputStep>& steps)
{
	if (!ImGui::GetCurrentContext())
	{
		CompleteError(req, "ImGui context is not initialized");
		return;
	}
	if (steps.empty())
	{
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	InputScript script;
	script.steps.swap(steps);
	script.req = req;
	gInputScripts.push_back(script);
}

static bool ParseMouseButton(const std::string& name, int& out)
{
	if (name.empty() || name == "left") { out = 0; return true; }
	if (name == "right") { out = 1; return true; }
	if (name == "middle") { out = 2; return true; }
	return false;
}

static void HandleEnterMaybeError(const std::shared_ptr<AutomationRequest>& req, const char* msg)
{
	CompleteError(req, msg);
}

static void ApplyModifierEvents(ImGuiIO& io)
{
	static const ImGuiKey keys[4] = { ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super };
	for (int i = 0; i < 4; i++)
	{
		if (gSynthMods[i] != gModsSent[i])
		{
			io.AddKeyEvent(keys[i], gSynthMods[i]);
			gModsSent[i] = gSynthMods[i];
		}
	}
}

static void ApplyButtonEvents(ImGuiIO& io)
{
	for (int i = 0; i < 3; i++)
	{
		if (gSynthButtons[i] != gButtonsSent[i])
		{
			io.AddMouseButtonEvent(i, gSynthButtons[i]);
			gButtonsSent[i] = gSynthButtons[i];
		}
	}
}

static bool ParseAppKeyBase(const std::string& token, unsigned& outKey)
{
	if (token.size() == 1)
	{
		char c = token[0];
		if (c >= 'a' && c <= 'z') { outKey = (unsigned)c; return true; }
		if (c >= '0' && c <= '9') { outKey = (unsigned)c; return true; }
	}
	if (token == "space") { outKey = SDLK_SPACE; return true; }
	if (token == "escape" || token == "esc") { outKey = SDLK_ESCAPE; return true; }
	if (token == "enter" || token == "return") { outKey = SDLK_RETURN; return true; }
	if (token == "tab") { outKey = SDLK_TAB; return true; }
	if (token == "backspace") { outKey = SDLK_BACKSPACE; return true; }
	if (token == "delete" || token == "del") { outKey = SDLK_DELETE; return true; }
	if (token == "home") { outKey = SDLK_HOME; return true; }
	if (token == "end") { outKey = SDLK_END; return true; }
	if (token == "pageup" || token == "page_up") { outKey = SDLK_PAGEUP; return true; }
	if (token == "pagedown" || token == "page_down") { outKey = SDLK_PAGEDOWN; return true; }
	if (token == "left") { outKey = SDLK_LEFT; return true; }
	if (token == "right") { outKey = SDLK_RIGHT; return true; }
	if (token == "up") { outKey = SDLK_UP; return true; }
	if (token == "down") { outKey = SDLK_DOWN; return true; }
	if (token.size() >= 2 && token[0] == 'f')
	{
		int n = atoi(token.c_str() + 1);
		if (n >= 1 && n <= 12) { outKey = SDLK_F1 + (n - 1); return true; }
	}
	return false;
}

static bool HandleAppKeyRequest(const std::shared_ptr<AutomationRequest>& req)
{
	auto it = req->params.find("combo");
	if (it == req->params.end() || it->second.empty())
	{
		CompleteError(req, "app_key requires combo");
		return true;
	}
	std::string combo = LowerTrim(it->second);
	std::vector<std::string> tokens;
	size_t pos = 0;
	while (pos <= combo.size())
	{
		size_t plus = combo.find('+', pos);
		std::string token = LowerTrim((plus == std::string::npos) ? combo.substr(pos) : combo.substr(pos, plus - pos));
		if (!token.empty()) tokens.push_back(token);
		if (plus == std::string::npos) break;
		pos = plus + 1;
	}
	if (tokens.empty())
	{
		CompleteError(req, "app_key: empty combo");
		return true;
	}
	bool ctrl = false, shift = false, alt = false;
	for (size_t i = 0; i + 1 < tokens.size(); i++)
	{
		if (tokens[i] == "ctrl" || tokens[i] == "control") ctrl = true;
		else if (tokens[i] == "shift") shift = true;
		else if (tokens[i] == "alt") alt = true;
		else { CompleteError(req, "app_key: unknown modifier " + tokens[i]); return true; }
	}
	unsigned base = 0;
	if (!ParseAppKeyBase(tokens.back(), base))
	{
		CompleteError(req, "app_key: unknown key " + tokens.back());
		return true;
	}
	if (base == SDLK_ESCAPE)
	{
		CompleteError(req, "app_key: escape would quit the app; use app_quit");
		return true;
	}
	if (base == SDLK_RETURN && alt)
	{
		CompleteError(req, "app_key: alt+enter toggles fullscreen and is not allowed");
		return true;
	}
	if (base == 'o')
	{
		CompleteError(req, "app_key: 'o' opens the package browser; use package_browser open_browser");
		return true;
	}
	if (ctrl && (base == 'x' || base == 'p'))
	{
		CompleteError(req, "app_key: ctrl+x/ctrl+p open blocking dialogs; use viewer/settings semantic tools");
		return true;
	}
	if (base == 's' && (ctrl || alt))
	{
		CompleteError(req, "app_key: ctrl+s/alt+s write screenshot files; use the screenshot tool");
		return true;
	}
	unsigned key = base;
	if (ctrl) key |= KEY_CTRL;
	else if (shift) key |= KEY_SHIFT;
	else if (alt) key |= KEY_ALT;
	if (!GCurrentApp)
	{
		CompleteError(req, "app_key: application is not initialized");
		return true;
	}
	TRY {
		GCurrentApp->ProcessKey(key, true);
		GCurrentApp->ProcessKey(key, false);
	} CATCH {
		GError.Reset();
		CompleteError(req, "app_key raised an exception");
		return true;
	}
	CompleteOk(req, "{\"ok\":true}");
	return true;
}

static bool HandleInputRequest(const std::shared_ptr<AutomationRequest>& req)
{
	const std::map<std::string, std::string>& p = req->params;
	if (req->op == "mouse_move")
	{
		float x, y;
		if (!GetParamFloat(p, "x", x) || !GetParamFloat(p, "y", y))
		{
			CompleteError(req, "mouse_move requires numeric x and y");
			return true;
		}
		std::vector<InputStep> steps;
		steps.push_back(MakeMousePosStep(x, y));
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "click")
	{
		float x, y;
		if (!GetParamFloat(p, "x", x) || !GetParamFloat(p, "y", y))
		{
			CompleteError(req, "click requires numeric x and y");
			return true;
		}
		int button = 0;
		std::string buttonName;
		auto bit = p.find("button");
		if (bit != p.end()) buttonName = LowerTrim(bit->second);
		if (!ParseMouseButton(buttonName, button))
		{
			CompleteError(req, "click: invalid button");
			return true;
		}
		int clicks = 1;
		if (p.find("clicks") != p.end() && !GetParamIntChecked(p, "clicks", clicks))
		{
			CompleteError(req, "click: invalid clicks");
			return true;
		}
		if (clicks < 1) clicks = 1;
		if (clicks > 3) clicks = 3;
		bool mods[4];
		auto mit = p.find("mods");
		if (!ParseModsString(mit == p.end() ? "" : mit->second, mods))
		{
			CompleteError(req, "click: invalid mods");
			return true;
		}
		std::vector<InputStep> steps;
		if (IsAnyMod(mods)) MakeModsStep(steps, mods);
		steps.push_back(MakeMousePosStep(x, y));
		for (int i = 0; i < clicks; i++)
		{
			steps.push_back(MakeMouseButtonStep(button, true));
			steps.push_back(MakeMouseButtonStep(button, false));
		}
		if (IsAnyMod(mods))
		{
			bool none[4] = { false, false, false, false };
			MakeModsStep(steps, none);
		}
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "drag")
	{
		float x1, y1, x2, y2;
		if (!GetParamFloat(p, "x1", x1) || !GetParamFloat(p, "y1", y1) || !GetParamFloat(p, "x2", x2) || !GetParamFloat(p, "y2", y2))
		{
			CompleteError(req, "drag requires numeric x1, y1, x2, y2");
			return true;
		}
		int button = 0;
		std::string buttonName;
		auto bit = p.find("button");
		if (bit != p.end()) buttonName = LowerTrim(bit->second);
		if (!ParseMouseButton(buttonName, button))
		{
			CompleteError(req, "drag: invalid button");
			return true;
		}
		int count = 8;
		if (p.find("steps") != p.end() && !GetParamIntChecked(p, "steps", count))
		{
			CompleteError(req, "drag: invalid steps");
			return true;
		}
		if (count < 1) count = 1;
		if (count > 200) count = 200;
		bool mods[4];
		auto mit = p.find("mods");
		if (!ParseModsString(mit == p.end() ? "" : mit->second, mods))
		{
			CompleteError(req, "drag: invalid mods");
			return true;
		}
		std::vector<InputStep> steps;
		if (IsAnyMod(mods)) MakeModsStep(steps, mods);
		steps.push_back(MakeMousePosStep(x1, y1));
		steps.push_back(MakeMouseButtonStep(button, true));
		for (int i = 1; i <= count; i++)
		{
			float t = (float)i / (float)count;
			steps.push_back(MakeMousePosStep(x1 + (x2 - x1) * t, y1 + (y2 - y1) * t));
		}
		steps.push_back(MakeMouseButtonStep(button, false));
		if (IsAnyMod(mods))
		{
			bool none[4] = { false, false, false, false };
			MakeModsStep(steps, none);
		}
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "scroll")
	{
		float x, y, dy, dx = 0;
		if (!GetParamFloat(p, "x", x) || !GetParamFloat(p, "y", y) || !GetParamFloat(p, "dy", dy))
		{
			CompleteError(req, "scroll requires numeric x, y, dy");
			return true;
		}
		auto dit = p.find("dx");
		if (dit != p.end() && !dit->second.empty() && !GetParamFloat(p, "dx", dx))
		{
			CompleteError(req, "scroll: invalid dx");
			return true;
		}
		std::vector<InputStep> steps;
		steps.push_back(MakeMousePosStep(x, y));
		InputStep wheel;
		wheel.type = InputStep::MOUSE_WHEEL;
		wheel.dx = dx;
		wheel.dy = dy;
		steps.push_back(wheel);
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "type_text")
	{
		auto tit = p.find("text");
		if (tit == p.end())
		{
			CompleteError(req, "type_text requires text");
			return true;
		}
		std::vector<std::string> chunks = SplitUtf8Chunks(tit->second, 256);
		std::vector<InputStep> steps;
		for (size_t i = 0; i < chunks.size(); i++)
		{
			InputStep s;
			s.type = InputStep::TEXT;
			s.text = chunks[i];
			steps.push_back(s);
		}
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "key")
	{
		auto kit = p.find("combo");
		if (kit == p.end() || kit->second.empty())
		{
			CompleteError(req, "key requires combo");
			return true;
		}
		int keyCode = 0;
		bool mods[4];
		if (!ParseImGuiKeyCombo(kit->second, keyCode, mods))
		{
			CompleteError(req, "key: invalid combo '" + kit->second + "'");
			return true;
		}
		std::vector<InputStep> steps;
		InputStep downStep;
		downStep.type = InputStep::KEY;
		downStep.key = keyCode;
		downStep.down = true;
		for (int i = 0; i < 4; i++) downStep.mods[i] = mods[i];
		steps.push_back(downStep);
		InputStep upStep;
		upStep.type = InputStep::KEY;
		upStep.key = keyCode;
		upStep.down = false;
		steps.push_back(upStep);
		PushInputScript(req, steps);
		return true;
	}
	if (req->op == "app_key")
	{
		return HandleAppKeyRequest(req);
	}
	return false;
}

static bool GetParamString(const std::map<std::string, std::string>& params, const char* key, std::string& out)
{
	auto it = params.find(key);
	if (it == params.end()) return false;
	out = it->second;
	return true;
}

static bool ParseBoolValue(const std::string& v, bool& out)
{
	if (v == "1" || v == "true" || v == "TRUE" || v == "True" || v == "on") { out = true; return true; }
	if (v == "0" || v == "false" || v == "FALSE" || v == "False" || v == "off" || v.empty()) { out = false; return true; }
	return false;
}

static bool ResolveGameTagChecked(const std::string& tag, int& outGame, std::string& error)
{
	if (tag.empty()) { error = "startup: empty game_tag"; return false; }
	if (!strnicmp(tag.c_str(), "ue4.", 4))
	{
		const char* v = tag.c_str() + 4;
		if (!*v) { error = "startup: invalid game_tag " + tag; return false; }
		for (const char* s = v; *s; s++)
		{
			if (!isdigit((unsigned char)*s)) { error = "startup: invalid game_tag " + tag; return false; }
		}
		int n = atoi(v);
		if (n > LATEST_SUPPORTED_UE4_VERSION)
		{
			error = "startup: unsupported ue4 version tag " + tag;
			return false;
		}
	}
	int g = FindGameTag(tag.c_str());
	if (g == -1)
	{
		error = "startup: unknown game_tag " + tag;
		return false;
	}
	outGame = g;
	return true;
}

static bool ParsePlatformValue(const std::string& s, int& out)
{
	std::string v = LowerTrim(s);
	if (v.empty()) return false;
	if (v == "auto" || v == "unknown") { out = PLATFORM_UNKNOWN; return true; }
	if (v == "pc" || v == "windows") { out = PLATFORM_PC; return true; }
	if (v == "xbox360") { out = PLATFORM_XBOX360; return true; }
	if (v == "ps3") { out = PLATFORM_PS3; return true; }
	if (v == "ps4") { out = PLATFORM_PS4; return true; }
	if (v == "switch" || v == "nsw") { out = PLATFORM_SWITCH; return true; }
	if (v == "ios") { out = PLATFORM_IOS; return true; }
	if (v == "android") { out = PLATFORM_ANDROID; return true; }
	char* endPtr = NULL;
	long n = strtol(v.c_str(), &endPtr, 10);
	if (endPtr != v.c_str() && *endPtr == 0) { out = (int)n; return true; }
	return false;
}

static bool ParseCompressionValue(const std::string& s, int& out)
{
	std::string v = LowerTrim(s);
	if (v.empty()) return false;
	if (v == "auto" || v == "default") { out = 0; return true; }
	if (v == "lzo") { out = COMPRESS_LZO; return true; }
	if (v == "zlib") { out = COMPRESS_ZLIB; return true; }
	if (v == "lzx") { out = COMPRESS_LZX; return true; }
	char* endPtr = NULL;
	long n = strtol(v.c_str(), &endPtr, 10);
	if (endPtr != v.c_str() && *endPtr == 0) { out = (int)n; return true; }
	return false;
}

static std::string BuildStartupJson(UIStartupDialog* dlg)
{
	if (!dlg) return "null";
	const CStartupSettings& o = dlg->GetOptions();
	std::string out = "{";
	out += "\"path\":" + JsonString(*o.GamePath) + ",";
	out += "\"game_override\":" + std::to_string(o.GameOverride) + ",";
	out += "\"selected_game\":" + std::to_string(dlg->GetSelectedGame()) + ",";
	out += "\"override_checked\":" + JsonBool(dlg->IsOverrideChecked()) + ",";
	out += "\"aes_url\":" + JsonString(*o.AesKeyUrl) + ",";
	out += "\"use_skeletal_mesh\":" + JsonBool(o.UseSkeletalMesh) + ",";
	out += "\"use_animation\":" + JsonBool(o.UseAnimation) + ",";
	out += "\"use_static_mesh\":" + JsonBool(o.UseStaticMesh) + ",";
	out += "\"use_vert_mesh\":" + JsonBool(o.UseVertMesh) + ",";
	out += "\"use_texture\":" + JsonBool(o.UseTexture) + ",";
	out += "\"use_morph_target\":" + JsonBool(o.UseMorphTarget) + ",";
	out += "\"use_lightmap_texture\":" + JsonBool(o.UseLightmapTexture) + ",";
	out += "\"use_sound\":" + JsonBool(o.UseSound) + ",";
	out += "\"use_scaleform\":" + JsonBool(o.UseScaleForm) + ",";
	out += "\"use_facefx\":" + JsonBool(o.UseFaceFx) + ",";
	out += "\"platform\":" + std::to_string(o.Platform) + ",";
	out += "\"package_compression\":" + std::to_string(o.PackageCompression);
	out += "}";
	return out;
}

static std::string BuildPackageBrowserJson(UIPackageDialog* dlg)
{
	if (!dlg) return "null";
	std::string out = "{";
	out += "\"append_mode\":" + JsonBool(dlg->IsAppendMode()) + ",";
	out += "\"all_count\":" + std::to_string(dlg->GetAllPackages().Num()) + ",";
	out += "\"displayed_count\":" + std::to_string(dlg->GetDisplayedPackages().Num()) + ",";
	out += "\"filter\":" + JsonString(dlg->GetSearchFilter()) + ",";
	out += "\"folder_filter\":" + JsonString(dlg->GetFolderSearchFilter()) + ",";
	out += "\"selected_folder_path\":" + JsonString(*dlg->GetSelectedFolderPath()) + ",";
	out += "\"flat_view\":" + JsonBool(dlg->IsFlatView()) + ",";
	out += "\"include_subfolders\":" + JsonBool(dlg->IsIncludeSubfolders()) + ",";
	out += "\"sort_column\":" + std::to_string(dlg->GetSortColumn()) + ",";
	out += "\"sort_ascending\":" + JsonBool(dlg->IsSortAscending()) + ",";
	const UIPackageDialog::PackageList& sel = dlg->GetMultiSelection();
	out += "\"selected_count\":" + std::to_string(sel.Num()) + ",";
	out += "\"selected\":[";
	FString tmp;
	int selCount = sel.Num();
	if (selCount > 500) selCount = 500;
	for (int i = 0; i < selCount; i++)
	{
		if (i) out += ",";
		sel[i]->GetRelativeName(tmp);
		out += JsonString(*tmp);
	}
	out += "],";
	out += "\"displayed\":[";
	const UIPackageDialog::PackageList& disp = dlg->GetDisplayedPackages();
	int dispCount = disp.Num();
	if (dispCount > 200) dispCount = 200;
	for (int i = 0; i < dispCount; i++)
	{
		const CGameFileInfo* f = disp[i];
		if (i) out += ",";
		f->GetRelativeName(tmp);
		out += "{\"name\":" + JsonString(*tmp);
		out += ",\"path\":" + JsonString(*f->GetPath());
		out += ",\"scanned\":" + JsonBool(f->IsPackageScanned);
		out += ",\"skeletal\":" + std::to_string((unsigned)f->NumSkeletalMeshes);
		out += ",\"static_meshes\":" + std::to_string((unsigned)f->NumStaticMeshes);
		out += ",\"animations\":" + std::to_string((unsigned)f->NumAnimations);
		out += ",\"textures\":" + std::to_string((unsigned)f->NumTextures);
		out += ",\"size_kb\":" + std::to_string((long long)f->SizeInKb + (long long)f->ExtraSizeInKb);
		out += "}";
	}
	out += "],";
	bool scanActive, scanCancelled, scanCompleted, scanSuccess, scanForce;
	int scanCur, scanTotal;
	char scanFile[256], scanTitle[64];
	{
		CMutex::ScopedLock lock(dlg->ScanState.Mutex);
		scanActive = dlg->ScanState.bActive;
		scanCancelled = dlg->ScanState.bCancelled;
		scanCompleted = dlg->ScanState.bCompleted;
		scanSuccess = dlg->ScanState.bSuccess;
		scanCur = dlg->ScanState.Current;
		scanTotal = dlg->ScanState.Total;
		scanForce = dlg->ScanState.bForceRescan;
		appStrncpyz(scanFile, dlg->ScanState.CurrentFile, sizeof(scanFile));
		appStrncpyz(scanTitle, dlg->ScanState.Title, sizeof(scanTitle));
	}
	out += "\"scan\":{";
	out += "\"active\":" + JsonBool(scanActive);
	out += ",\"cancelled\":" + JsonBool(scanCancelled);
	out += ",\"completed\":" + JsonBool(scanCompleted);
	out += ",\"success\":" + JsonBool(scanSuccess);
	out += ",\"current\":" + std::to_string(scanCur);
	out += ",\"total\":" + std::to_string(scanTotal);
	out += ",\"current_file\":" + JsonString(scanFile);
	out += ",\"title\":" + JsonString(scanTitle);
	out += ",\"force_rescan\":" + JsonBool(scanForce);
	out += "}";
	out += "}";
	return out;
}

static void HandleStartupOp(const std::shared_ptr<AutomationRequest>& req)
{
	UIStartupDialog* dlg = UIStartupDialog::GetActive();
	if (!dlg)
	{
		CompleteError(req, "startup dialog is not active");
		return;
	}
	const std::map<std::string, std::string>& params = req->params;
	std::string action;
	if (!GetParamString(params, "action", action) || action.empty())
	{
		CompleteError(req, "startup requires action");
		return;
	}
	if (action == "confirm")
	{
		dlg->AutoConfirm();
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "cancel")
	{
		dlg->AutoCancel();
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action != "set")
	{
		CompleteError(req, "unknown startup action: " + action);
		return;
	}
	static const char* known[] = {
		"op", "action", "path", "game_tag", "game_override", "aes_url", "override",
		"skeletal", "animation", "static", "vert", "texture", "morph", "lightmap",
		"sound", "scaleform", "facefx", "platform", "compression"
	};
	for (auto it = params.begin(); it != params.end(); ++it)
	{
		bool ok = false;
		for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
		{
			if (it->first == known[i]) { ok = true; break; }
		}
		if (!ok)
		{
			CompleteError(req, "startup: unknown field " + it->first);
			return;
		}
	}
	CStartupSettings& o = dlg->GetOptions();
	for (auto it = params.begin(); it != params.end(); ++it)
	{
		const std::string& key = it->first;
		const std::string& val = it->second;
		if (key == "op" || key == "action") continue;
		if (key == "path") { o.SetPath(val.c_str()); continue; }
		if (key == "aes_url") { o.AesKeyUrl = val.c_str(); continue; }
		if (key == "game_tag")
		{
			int gameEnum = 0;
			std::string err;
			if (!ResolveGameTagChecked(val, gameEnum, err)) { CompleteError(req, err); return; }
			dlg->GetSelectedGameRef() = gameEnum;
			dlg->GetOverrideRef() = true;
			continue;
		}
		if (key == "game_override")
		{
			char* endPtr = NULL;
			long g = strtol(val.c_str(), &endPtr, 10);
			if (endPtr == val.c_str() || *endPtr != 0) { CompleteError(req, "startup: invalid game_override"); return; }
			dlg->GetSelectedGameRef() = (int)g;
			dlg->GetOverrideRef() = true;
			continue;
		}
		bool bval = false;
		if (key == "override")
		{
			if (!ParseBoolValue(val, bval)) { CompleteError(req, "startup: invalid override"); return; }
			dlg->GetOverrideRef() = bval;
			continue;
		}
		if (key == "skeletal" || key == "animation" || key == "static" || key == "vert" || key == "texture" || key == "morph" || key == "lightmap" || key == "sound" || key == "scaleform" || key == "facefx")
		{
			if (!ParseBoolValue(val, bval)) { CompleteError(req, "startup: invalid boolean for " + key); return; }
			if (key == "skeletal") o.UseSkeletalMesh = bval;
			else if (key == "animation") o.UseAnimation = bval;
			else if (key == "static") o.UseStaticMesh = bval;
			else if (key == "vert") o.UseVertMesh = bval;
			else if (key == "texture") o.UseTexture = bval;
			else if (key == "morph") o.UseMorphTarget = bval;
			else if (key == "lightmap") o.UseLightmapTexture = bval;
			else if (key == "sound") o.UseSound = bval;
			else if (key == "scaleform") o.UseScaleForm = bval;
			else if (key == "facefx") o.UseFaceFx = bval;
			continue;
		}
		if (key == "platform")
		{
			int p = 0;
			if (!ParsePlatformValue(val, p)) { CompleteError(req, "startup: invalid platform"); return; }
			o.Platform = p;
			continue;
		}
		if (key == "compression")
		{
			int c = 0;
			if (!ParseCompressionValue(val, c)) { CompleteError(req, "startup: invalid compression"); return; }
			o.PackageCompression = c;
			continue;
		}
	}
	CompleteOk(req, BuildStartupJson(dlg));
}

static void HandleOpenPackageBrowserRequest(const std::shared_ptr<AutomationRequest>& req)
{
	if (!gScreens.empty() && gScreens.back() == "package_browser")
	{
		CompleteOk(req, "{\"scheduled\":false,\"already_open\":true}");
		return;
	}
	bool append = false;
	auto it = req->params.find("append");
	if (it != req->params.end())
	{
		bool b = false;
		if (!ParseBoolValue(it->second, b)) { CompleteError(req, "open_package_browser: invalid append"); return; }
		append = b;
	}
	UIManager::DeferShowPackageUI(append);
	CompleteOk(req, "{\"scheduled\":true}");
}

static void HandlePackageBrowserOp(const std::shared_ptr<AutomationRequest>& req)
{
	UIPackageDialog* dlg = UIPackageDialog::GetActive();
	if (!dlg)
	{
		CompleteError(req, "package browser is not active");
		return;
	}
	const std::map<std::string, std::string>& params = req->params;
	std::string action;
	if (!GetParamString(params, "action", action) || action.empty())
	{
		CompleteError(req, "package_browser requires action");
		return;
	}
	auto getText = [&](const char* key, std::string& out) -> bool
	{
		auto it = params.find(key);
		if (it == params.end()) { CompleteError(req, std::string("package_browser: missing field ") + key); return false; }
		out = it->second;
		return true;
	};
	auto getBool = [&](const char* key, bool& out, bool required) -> bool
	{
		auto it = params.find(key);
		if (it == params.end())
		{
			if (required) { CompleteError(req, std::string("package_browser: missing field ") + key); return false; }
			return true;
		}
		if (!ParseBoolValue(it->second, out)) { CompleteError(req, std::string("package_browser: invalid boolean ") + key); return false; }
		return true;
	};
	if (action == "set_filter")
	{
		std::string text;
		if (!getText("text", text)) return;
		dlg->AutoSetFilter(text.c_str());
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "set_folder_filter")
	{
		std::string text;
		if (!getText("text", text)) return;
		dlg->AutoSetFolderFilter(text.c_str());
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "select_folder")
	{
		std::string path;
		if (!getText("path", path)) return;
		bool found = dlg->AutoSelectFolder(path.c_str());
		CompleteOk(req, std::string("{\"found\":") + JsonBool(found) + "}");
		return;
	}
	if (action == "select_package" || action == "add_selection")
	{
		std::string name;
		if (!getText("name", name)) return;
		int index = (action == "select_package") ? dlg->AutoSelectPackage(name.c_str()) : dlg->AutoAddSelection(name.c_str());
		CompleteOk(req, "{\"index\":" + std::to_string(index) + ",\"found\":" + JsonBool(index >= 0) + "}");
		return;
	}
	if (action == "clear_selection") { dlg->AutoClearSelection(); CompleteOk(req, "{\"ok\":true}"); return; }
	if (action == "select_all") { dlg->AutoSelectAll(); CompleteOk(req, "{\"ok\":true}"); return; }
	if (action == "set_flat_view" || action == "set_include_subfolders")
	{
		bool value = false;
		if (!getBool("value", value, true)) return;
		if (action == "set_flat_view") dlg->AutoSetFlatView(value);
		else dlg->AutoSetIncludeSubfolders(value);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "set_sort")
	{
		int column = 0;
		if (!GetParamIntChecked(params, "column", column) || column < 0 || column > 5)
		{
			CompleteError(req, "package_browser: invalid column");
			return;
		}
		bool ascending = true;
		if (!getBool("ascending", ascending, true)) return;
		dlg->AutoSetSort(column, ascending);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "open" || action == "append" || action == "export" || action == "cancel")
	{
		UIPackageDialog::EResult res = UIPackageDialog::CANCEL;
		if (action == "open") res = UIPackageDialog::OPEN;
		else if (action == "append") res = UIPackageDialog::APPEND;
		else if (action == "export") res = UIPackageDialog::EXPORT;
		dlg->AutoFinish(res);
		CompleteOk(req, std::string("{\"result\":\"") + action + "\"}");
		return;
	}
	if (action == "scan")
	{
		bool force = false;
		if (!getBool("force", force, false)) return;
		dlg->AutoStartScan(force);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "cancel_scan")
	{
		dlg->AutoCancelScan();
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	CompleteError(req, "unknown package_browser action: " + action);
}

static std::string BuildStateJson()
{
	std::string mode = gScreens.empty() ? "idle" : gScreens.back();

	SDL_Window* win = GCurrentApp ? GCurrentApp->GetWindow() : NULL;
	std::string title;
	int width = 0, height = 0;
	bool minimized = false, hidden = false, focused = false;
	if (win)
	{
		const char* t = SDL_GetWindowTitle(win);
		if (t) title = t;
		SDL_GetWindowSize(win, &width, &height);
		Uint32 flags = SDL_GetWindowFlags(win);
		minimized = (flags & SDL_WINDOW_MINIMIZED) != 0;
		hidden = (flags & SDL_WINDOW_HIDDEN) != 0;
		focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
	}

	float dispW = 0, dispH = 0, mouseX = 0, mouseY = 0;
	bool wantMouse = false, wantKeyboard = false;
	bool mouseDown[3] = { false, false, false };
	if (ImGui::GetCurrentContext())
	{
		ImGuiIO& io = ImGui::GetIO();
		dispW = io.DisplaySize.x;
		dispH = io.DisplaySize.y;
		mouseX = io.MousePos.x;
		mouseY = io.MousePos.y;
		wantMouse = io.WantCaptureMouse;
		wantKeyboard = io.WantCaptureKeyboard;
		for (int i = 0; i < 3; i++) mouseDown[i] = io.MouseDown[i];
	}

	std::string err = GError.History;
	if (err.size() > 2000) err.resize(2000);

	std::string out = "{";
	out += "\"app\":{";
	out += "\"pid\":" + std::to_string((unsigned long)GetCurrentProcessId()) + ",";
	out += "\"exe\":" + JsonString(gExePath) + ",";
	out += "\"title\":" + JsonString(title) + ",";
	out += "\"width\":" + std::to_string(width) + ",";
	out += "\"height\":" + std::to_string(height) + ",";
	out += "\"minimized\":" + JsonBool(minimized) + ",";
	out += "\"hidden\":" + JsonBool(hidden) + ",";
	out += "\"focused\":" + JsonBool(focused) + ",";
	out += "\"mode\":" + JsonString(mode) + ",";
	out += "\"error_history\":" + JsonString(err);
	out += "},";
	out += "\"imgui\":{";
	char fbuf[512];
	snprintf(fbuf, sizeof(fbuf), "\"display_width\":%.3f,\"display_height\":%.3f,\"mouse_x\":%.3f,\"mouse_y\":%.3f,",
		dispW, dispH, mouseX, mouseY);
	out += fbuf;
	out += "\"mouse_down\":[" + JsonBool(mouseDown[0]) + "," + JsonBool(mouseDown[1]) + "," + JsonBool(mouseDown[2]) + "],";
	out += "\"click_count\":" + std::to_string(gImguiClickCount) + ",";
	out += "\"want_capture_mouse\":" + JsonBool(wantMouse) + ",";
	out += "\"want_capture_keyboard\":" + JsonBool(wantKeyboard);
	out += "},";
	out += "\"startup\":" + BuildStartupJson(UIStartupDialog::GetActive()) + ",";
	out += "\"package_browser\":" + BuildPackageBrowserJson(UIPackageDialog::GetActive()) + ",";
	out += "\"modals\":{";
	out += "\"about\":" + JsonBool(UIModals::IsAboutOpen());
	out += ",\"error\":" + JsonBool(UIModals::IsErrorOpen());
	out += ",\"scan\":" + JsonBool(UIModals::IsPackageScanOpen());
	out += ",\"ue4_version\":" + JsonBool(mode == "ue4_version_modal");
	out += ",\"ue4_aes\":" + JsonBool(mode == "ue4_aes_modal");
	out += "}";
	out += "}";
	return out;
}

static void CompleteOk(const std::shared_ptr<AutomationRequest>& req, const std::string& resultJson)
{
	std::lock_guard<std::mutex> lock(req->mutex);
	req->response = "{\"ok\":true,\"result\":" + resultJson + "}";
	req->done = true;
	req->cv.notify_all();
}

static void CompleteError(const std::shared_ptr<AutomationRequest>& req, const std::string& message)
{
	std::lock_guard<std::mutex> lock(req->mutex);
	req->response = ErrorBody(message);
	req->done = true;
	req->cv.notify_all();
}

static void ProcessRequest(const std::shared_ptr<AutomationRequest>& req)
{
	if (HandleInputRequest(req)) return;
	if (req->op == "open_package_browser") { HandleOpenPackageBrowserRequest(req); return; }
	if (req->op == "startup") { HandleStartupOp(req); return; }
	if (req->op == "package_browser") { HandlePackageBrowserOp(req); return; }
	if (req->op == "state")
	{
		CompleteOk(req, BuildStateJson());
	}
	else if (req->op == "logs")
	{
		CompleteOk(req, HandleLogs(req->params));
	}
	else if (req->op == "screenshot")
	{
		SDL_Window* win = GCurrentApp ? GCurrentApp->GetWindow() : NULL;
		if (!win)
		{
			CompleteError(req, "screenshot not captured: no SDL window");
			return;
		}
		if (gPendingScreenshot)
		{
			CompleteError(gPendingScreenshot, "screenshot superseded by a newer request");
		}
		gPendingScreenshot = req;
	}
	else if (req->op == "quit")
	{
		CompleteOk(req, "{\"exiting\":true}");
		if (GCurrentApp) GCurrentApp->Exit();
		SDL_Event ev;
		SDL_zero(ev);
		ev.type = SDL_QUIT;
		SDL_PushEvent(&ev);
	}
	else
	{
		CompleteError(req, "unsupported op: " + req->op);
	}
}

static void HandleConnection(SOCKET client)
{
	DWORD timeout = 15000;
	setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
	setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout));

	std::string data;
	char buf[4096];
	size_t headerEnd = std::string::npos;
	while (data.size() < 65536)
	{
		int n = recv(client, buf, sizeof(buf), 0);
		if (n <= 0) break;
		data.append(buf, (size_t)n);
		headerEnd = data.find("\r\n\r\n");
		if (headerEnd != std::string::npos) break;
	}
	if (headerEnd == std::string::npos)
	{
		SendHttpResponse(client, "400 Bad Request", ErrorBody("incomplete HTTP headers"));
		return;
	}

	std::string head = data.substr(0, headerEnd);
	std::string body = data.substr(headerEnd + 4);

	size_t lineEnd = head.find("\r\n");
	std::string requestLine = (lineEnd == std::string::npos) ? head : head.substr(0, lineEnd);
	size_t sp1 = requestLine.find(' ');
	size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : requestLine.find(' ', sp1 + 1);
	std::string method = (sp1 == std::string::npos) ? requestLine : requestLine.substr(0, sp1);
	std::string path = (sp1 == std::string::npos) ? "" : requestLine.substr(sp1 + 1, sp2 == std::string::npos ? std::string::npos : sp2 - sp1 - 1);

	std::map<std::string, std::string> headers;
	if (lineEnd != std::string::npos)
	{
		size_t pos = lineEnd + 2;
		while (pos < head.size())
		{
			size_t next = head.find("\r\n", pos);
			if (next == std::string::npos) next = head.size();
			std::string line = head.substr(pos, next - pos);
			size_t colon = line.find(':');
			if (colon != std::string::npos)
			{
				headers[LowerTrim(line.substr(0, colon))] = LowerTrim(line.substr(colon + 1));
			}
			pos = next + 2;
		}
	}

	if (method != "POST")
	{
		SendHttpResponse(client, "405 Method Not Allowed", ErrorBody("only POST is supported"));
		return;
	}
	if (path != "/rpc")
	{
		SendHttpResponse(client, "404 Not Found", ErrorBody("unknown path"));
		return;
	}
	auto tokenIt = headers.find("x-umodel-token");
	if (tokenIt == headers.end() || tokenIt->second != gToken)
	{
		SendHttpResponse(client, "401 Unauthorized", ErrorBody("invalid token"));
		return;
	}

	int contentLength = 0;
	auto clIt = headers.find("content-length");
	if (clIt != headers.end())
	{
		char* endPtr = NULL;
		long v = strtol(clIt->second.c_str(), &endPtr, 10);
		if (endPtr == clIt->second.c_str() || v < 0 || v > 65536)
		{
			SendHttpResponse(client, "400 Bad Request", ErrorBody("invalid Content-Length"));
			return;
		}
		contentLength = (int)v;
	}
	if ((int)body.size() < contentLength)
	{
		while ((int)body.size() < contentLength && body.size() < 70000)
		{
			int n = recv(client, buf, sizeof(buf), 0);
			if (n <= 0) break;
			body.append(buf, (size_t)n);
		}
	}
	if ((int)body.size() < contentLength)
	{
		SendHttpResponse(client, "400 Bad Request", ErrorBody("incomplete request body"));
		return;
	}
	body.resize((size_t)contentLength);

	std::map<std::string, std::string> params = ParseForm(body);
	auto opIt = params.find("op");
	if (opIt == params.end() || opIt->second.empty())
	{
		SendHttpResponse(client, "400 Bad Request", ErrorBody("missing op"));
		return;
	}

	std::shared_ptr<AutomationRequest> req(new AutomationRequest());
	req->op = opIt->second;
	req->params = params;
	{
		std::lock_guard<std::mutex> lock(gQueueMutex);
		gQueue.push_back(req);
	}

	std::string response;
	{
		std::unique_lock<std::mutex> lock(req->mutex);
		if (!req->cv.wait_for(lock, std::chrono::seconds(15), [&req]() { return req->done; }))
		{
			std::string tmsg = (req->op == "screenshot")
				? "screenshot not captured: timed out waiting for a rendered frame (window minimized/hidden or app busy)"
				: "request timed out waiting for main thread";
			SendHttpResponse(client, "504 Gateway Timeout", ErrorBody(tmsg));
			return;
		}
		response = req->response;
	}
	SendHttpResponse(client, "200 OK", response);
}

static void ServerThread()
{
	while (gRunning.load())
	{
		fd_set rfds;
		FD_ZERO(&rfds);
		FD_SET(gListenSocket, &rfds);
		struct timeval tv;
		tv.tv_sec = 0;
		tv.tv_usec = 200000;
		int sel = select(0, &rfds, NULL, NULL, &tv);
		if (!gRunning.load()) break;
		if (sel > 0 && FD_ISSET(gListenSocket, &rfds))
		{
			SOCKET client = accept(gListenSocket, NULL, NULL);
			if (client != INVALID_SOCKET)
			{
				HandleConnection(client);
				closesocket(client);
			}
		}
		else if (sel < 0)
		{
			Sleep(10);
		}
	}
}

} // anonymous namespace

void Init()
{
	if (gInitialized) return;
	const char* env = getenv("UMODEL_AUTOMATION");
	if (env && (_stricmp(env, "0") == 0 || _stricmp(env, "off") == 0))
	{
		return;
	}

	WSADATA wsaData;
	if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return;

	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
	{
		WSACleanup();
		return;
	}

	sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = htons(0);
	if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0)
	{
		closesocket(s);
		WSACleanup();
		return;
	}
	int addrLen = sizeof(addr);
	if (getsockname(s, (sockaddr*)&addr, &addrLen) != 0)
	{
		closesocket(s);
		WSACleanup();
		return;
	}
	gPort = ntohs(addr.sin_port);
	if (listen(s, 8) != 0)
	{
		closesocket(s);
		WSACleanup();
		return;
	}
	gListenSocket = s;
	gExePath = GetExePath();
	gDiscoveryFile = DirName(gExePath) + "\\umodel-automation.json";
	gToken = GenerateToken();
	gPid = (unsigned long)GetCurrentProcessId();
	WriteDiscovery();

	GAppLogSink = &LogSink;
	gRunning.store(true);
	gServerThread = std::thread(ServerThread);
	gInitialized = true;
}

void Shutdown()
{
	if (!gInitialized) return;
	gRunning.store(false);
	if (gServerThread.joinable()) gServerThread.join();
	if (gListenSocket != INVALID_SOCKET)
	{
		closesocket(gListenSocket);
		gListenSocket = INVALID_SOCKET;
	}
	if (GAppLogSink == &LogSink) GAppLogSink = NULL;
	RemoveDiscoveryIfOwned();
	WSACleanup();
	gScreens.clear();
	gInitialized = false;
}

void Pump()
{
	if (!gInitialized) return;
	static bool inPump = false;
	if (inPump) return;
	inPump = true;
	std::deque<std::shared_ptr<AutomationRequest> > local;
	{
		std::lock_guard<std::mutex> lock(gQueueMutex);
		local.swap(gQueue);
	}
	for (size_t i = 0; i < local.size(); i++)
	{
		ProcessRequest(local[i]);
	}
	inPump = false;
}

void BeforeImGuiFrame()
{
	if (!ImGui::GetCurrentContext()) return;
	ImGuiIO& io = ImGui::GetIO();

	InputStep* step = NULL;
	if (!gInputScripts.empty() && !gInputScripts.front().finished)
	{
		InputScript& script = gInputScripts.front();
		if (script.nextStep < script.steps.size())
		{
			step = &script.steps[script.nextStep];
			// Apply state-changing parts before emitting queued ImGui events.
			if (step->type == InputStep::MOUSE_POS)
			{
				gPointerActive = true;
				gSynthMouseX = step->x;
				gSynthMouseY = step->y;
			}
			else if (step->type == InputStep::MOUSE_BUTTON)
			{
				gPointerActive = true;
				if (step->button >= 0 && step->button < 3) gSynthButtons[step->button] = step->down;
			}
			else if (step->type == InputStep::MODS)
			{
				for (int i = 0; i < 4; i++) gSynthMods[i] = step->mods[i];
			}
			else if (step->type == InputStep::KEY)
			{
				for (int i = 0; i < 4; i++) gSynthMods[i] = step->down ? step->mods[i] : false;
			}
		}
	}

	// Re-assert synthetic pointer state after the SDL backend's NewFrame so the
	// backend's real-cursor fallback cannot overwrite the synthetic position.
	if (gPointerActive) io.AddMousePosEvent(gSynthMouseX, gSynthMouseY);
	ApplyModifierEvents(io);
	ApplyButtonEvents(io);

	if (step)
	{
		switch (step->type)
		{
		case InputStep::MOUSE_WHEEL:
			io.AddMouseWheelEvent(step->dx, step->dy);
			break;
		case InputStep::TEXT:
			if (!step->text.empty()) io.AddInputCharactersUTF8(step->text.c_str());
			break;
		case InputStep::KEY:
			io.AddKeyEvent((ImGuiKey)step->key, step->down);
			break;
		default:
			break;
		}
		InputScript& script = gInputScripts.front();
		script.nextStep++;
		if (script.nextStep >= script.steps.size()) script.finished = true;
	}
}

void OnFrameRendered()
{
	if (ImGui::GetCurrentContext())
	{
		ImGuiIO& io = ImGui::GetIO();
		int frame = ImGui::GetFrameCount();
		if (io.MouseClicked[0] && gImguiLastClickFrame != frame)
		{
			gImguiLastClickFrame = frame;
			gImguiClickCount++;
		}
	}

	if (!gInputScripts.empty() && gInputScripts.front().finished)
	{
		InputScript script = gInputScripts.front();
		gInputScripts.pop_front();
		CompleteOk(script.req, "{\"ok\":true}");
	}

	if (!gPendingScreenshot) return;
	std::shared_ptr<AutomationRequest> req = gPendingScreenshot;
	gPendingScreenshot.reset();
	SDL_Window* win = GCurrentApp ? GCurrentApp->GetWindow() : NULL;
	if (!win)
	{
		CompleteError(req, "screenshot not captured: no SDL window");
		return;
	}
	int w = 0, h = 0;
	SDL_GetWindowSize(win, &w, &h);
	if (w <= 0 || h <= 0)
	{
		CompleteError(req, "screenshot not captured: zero-sized window");
		return;
	}
	std::vector<unsigned char> pixels((size_t)w * (size_t)h * 4);
	glFinish();
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
	{
		char msg[64];
		snprintf(msg, sizeof(msg), "screenshot not captured: glReadPixels error 0x%x", (unsigned int)err);
		CompleteError(req, msg);
		return;
	}
	std::string result = "{\"width\":" + std::to_string(w) + ",\"height\":" + std::to_string(h)
		+ ",\"format\":\"rgba\",\"pixels_base64\":\"" + Base64Encode(pixels.data(), pixels.size()) + "\"}";
	CompleteOk(req, result);
}

void PushScreen(const char* name)
{
	if (name) gScreens.push_back(name);
}

void PopScreen()
{
	if (!gScreens.empty()) gScreens.pop_back();
}

ScreenScope::ScreenScope(const char* name)
{
	PushScreen(name);
}

ScreenScope::~ScreenScope()
{
	PopScreen();
}

} // namespace UIAutomation

#else // HAS_UI && _WIN32

namespace UIAutomation
{
void Init() {}
void Shutdown() {}
void Pump() {}
void BeforeImGuiFrame() {}
void OnFrameRendered() {}
void PushScreen(const char*) {}
void PopScreen() {}
ScreenScope::ScreenScope(const char*) {}
ScreenScope::~ScreenScope() {}
}

#endif // HAS_UI && _WIN32