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
#include <cerrno>
#include <cmath>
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
#include "UISettings.h"
#include "UIProgress.h"
#include "UIMenuBar.h"
#include "GameDatabase.h"
#include "UmodelTool/UmodelApp.h"
#include "UnObject.h"
#include "Viewers/ViewerUI.h"
#include "Viewers/ObjectViewer.h"
#include "MeshInstance/MeshInstance.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealPackage/PackageUtils.h"
#include "UnrealPackage/UnPackage.h"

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
	std::atomic<bool> abandoned{false};
	std::string response;
};

struct Connection
{
	SOCKET socket = INVALID_SOCKET;
	std::thread thread;
	std::atomic<bool> done{false};

	~Connection()
	{
		if (socket != INVALID_SOCKET)
		{
			closesocket(socket);
			socket = INVALID_SOCKET;
		}
	}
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

static std::mutex gConnectionsMutex;
static std::vector<std::shared_ptr<Connection> > gConnections;

static std::mutex gActiveRequestsMutex;
static std::vector<std::shared_ptr<AutomationRequest> > gActiveRequests;
static std::atomic<bool> gShuttingDown(false);

static int GetRequestTimeoutMs(const std::string& op, const std::map<std::string, std::string>& params)
{
	if (op == "viewer")
	{
		auto it = params.find("action");
		if (it != params.end() && it->second == "export") return 300000;
		return 15000;
	}
	if (op == "state" || op == "logs" || op == "quit") return 5000;
	return 15000;
}

// Screenshot request waiting for the next rendered frame (main thread only).
static std::shared_ptr<AutomationRequest> gPendingScreenshot;

static void AbandonRequest(const std::shared_ptr<AutomationRequest>& req);

struct ActiveRequestScope
{
	std::shared_ptr<AutomationRequest> req;
	explicit ActiveRequestScope(const std::shared_ptr<AutomationRequest>& r) : req(r) {}
	~ActiveRequestScope()
	{
		std::lock_guard<std::mutex> lock(gActiveRequestsMutex);
		for (size_t i = 0; i < gActiveRequests.size(); i++)
		{
			if (gActiveRequests[i] == req)
			{
				gActiveRequests.erase(gActiveRequests.begin() + (ptrdiff_t)i);
				break;
			}
		}
	}
};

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
static int gSynthKeyDown = 0; // ImGuiKey currently held down by a synthetic script
static int gImguiClickCount = 0;
static int gImguiLastClickFrame = -1;

static bool GetParamFloat(const std::map<std::string, std::string>& params, const char* key, float& out)
{
	auto it = params.find(key);
	if (it == params.end() || it->second.empty()) return false;
	char* endPtr = NULL;
	double v = strtod(it->second.c_str(), &endPtr);
	if (endPtr == it->second.c_str() || (endPtr && *endPtr != 0)) return false;
	if (!std::isfinite(v) || v > 1e30 || v < -1e30) return false;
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
	if (shift) key |= KEY_SHIFT;
	if (alt) key |= KEY_ALT;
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
	errno = 0;
	long n = strtol(v.c_str(), &endPtr, 10);
	if (endPtr != v.c_str() && *endPtr == 0 && errno != ERANGE && n >= 0 && n < PLATFORM_COUNT)
	{
		out = (int)n;
		return true;
	}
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
	errno = 0;
	long n = strtol(v.c_str(), &endPtr, 10);
	if (endPtr != v.c_str() && *endPtr == 0 && errno != ERANGE)
	{
		if (n == 0 || n == COMPRESS_ZLIB || n == COMPRESS_LZO || n == COMPRESS_LZX)
		{
			out = (int)n;
			return true;
		}
	}
	return false;
}

static bool ParseGameOverrideValue(const std::string& s, int& out)
{
	if (s.empty()) return false;
	char* endPtr = NULL;
	errno = 0;
	long long g = strtoll(s.c_str(), &endPtr, 10);
	if (endPtr == s.c_str() || *endPtr != 0 || errno == ERANGE) return false;
	if (g < 0 || g > 2147483647LL) return false;
	out = (int)g;
	return true;
}

static std::string BuildStartupJson(UIStartupDialog* dlg)
{
	if (!dlg) return "null";
	dlg->RefreshDetectedGame();
	const CStartupSettings& o = dlg->GetOptions();
	std::string out = "{";
	out += "\"path\":" + JsonString(*o.GamePath) + ",";
	out += "\"game_override\":" + std::to_string(o.GameOverride) + ",";
	out += "\"game_override_enabled\":" + JsonBool(o.GameOverrideEnabled) + ",";
	out += "\"selected_game\":" + std::to_string(dlg->GetSelectedGame()) + ",";
	out += "\"selected_game_name\":" + JsonString(GetGameDisplayName(dlg->GetSelectedGame())) + ",";
	out += "\"detected_game\":" + std::to_string(dlg->GetDetectedGame()) + ",";
	out += "\"detected_game_name\":" + JsonString(GetGameDisplayName(dlg->GetDetectedGame())) + ",";
	out += "\"override_checked\":" + JsonBool(dlg->IsOverrideChecked()) + ",";
	out += "\"aes_url\":" + JsonString(*o.AesKeyUrl) + ",";
	out += "\"saved_directories\":[";
	for (int i = 0; i < o.GameProfiles.Num(); i++)
	{
		const CGameProfile& p = o.GameProfiles[i];
		if (i) out += ",";
		out += "{\"index\":" + std::to_string(i);
		out += ",\"path\":" + JsonString(*p.GamePath);
		out += ",\"game_id\":" + std::to_string(p.GameId);
		out += ",\"game\":" + JsonString(GetGameDisplayName(p.GameId));
		out += ",\"aes_url\":" + JsonString(*p.AesKeyUrl);
		out += ",\"override\":" + JsonBool(p.bOverrideGame);
		out += "}";
	}
	out += "],";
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
	if (action != "set" && action != "select_saved")
	{
		CompleteError(req, "unknown startup action: " + action);
		return;
	}
	static const char* known[] = {
		"op", "action", "path", "game_tag", "game_override", "aes_url", "override",
		"skeletal", "animation", "static", "vert", "texture", "morph", "lightmap",
		"sound", "scaleform", "facefx", "platform", "compression", "index"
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

	// Validate and parse every supplied field before mutating the dialog.
	std::string newPath, newAesUrl;
	bool hasPath = false, hasAesUrl = false;
	bool hasGame = false;
	int gameEnum = 0;
	bool hasOverride = false;
	bool overrideValue = false;
	bool hasIndex = false;
	int indexVal = 0;
	std::map<std::string, bool> flagVals;
	int platformVal = 0;
	bool hasPlatform = false;
	int compressionVal = 0;
	bool hasCompression = false;
	for (auto it = params.begin(); it != params.end(); ++it)
	{
		const std::string& key = it->first;
		const std::string& val = it->second;
		if (key == "op" || key == "action") continue;
		if (key == "path") { newPath = val; hasPath = true; continue; }
		if (key == "aes_url") { newAesUrl = val; hasAesUrl = true; continue; }
		if (key == "game_tag")
		{
			int gameEnumValue = 0;
			std::string err;
			if (!ResolveGameTagChecked(val, gameEnumValue, err)) { CompleteError(req, err); return; }
			gameEnum = gameEnumValue;
			hasGame = true;
			continue;
		}
		if (key == "game_override")
		{
			int gameEnumValue = 0;
			if (!ParseGameOverrideValue(val, gameEnumValue)) { CompleteError(req, "startup: invalid game_override"); return; }
			gameEnum = gameEnumValue;
			hasGame = true;
			continue;
		}
		if (key == "override")
		{
			bool bval = false;
			if (!ParseBoolValue(val, bval)) { CompleteError(req, "startup: invalid override"); return; }
			hasOverride = true;
			overrideValue = bval;
			continue;
		}
		if (key == "skeletal" || key == "animation" || key == "static" || key == "vert" || key == "texture" || key == "morph" || key == "lightmap" || key == "sound" || key == "scaleform" || key == "facefx")
		{
			bool bval = false;
			if (!ParseBoolValue(val, bval)) { CompleteError(req, "startup: invalid boolean for " + key); return; }
			flagVals[key] = bval;
			continue;
		}
		if (key == "index")
		{
			int idx = 0;
			if (!ParseGameOverrideValue(val, idx) || val.empty() || val[0] == '-')
			{
				CompleteError(req, "startup: invalid index");
				return;
			}
			hasIndex = true;
			indexVal = idx;
			continue;
		}
		if (key == "platform")
		{
			int p = 0;
			if (!ParsePlatformValue(val, p)) { CompleteError(req, "startup: invalid platform"); return; }
			platformVal = p;
			hasPlatform = true;
			continue;
		}
		if (key == "compression")
		{
			int comp = 0;
			if (!ParseCompressionValue(val, comp)) { CompleteError(req, "startup: invalid compression"); return; }
			compressionVal = comp;
			hasCompression = true;
			continue;
		}
	}

	if (action == "select_saved")
	{
		if (hasPath == hasIndex || hasGame || hasAesUrl || hasOverride || !flagVals.empty() || hasPlatform || hasCompression)
		{
			CompleteError(req, "startup select_saved requires exactly one of path or index");
			return;
		}
		const CStartupSettings& cur = dlg->GetOptions();
		int idx = -1;
		if (hasIndex)
		{
			if (indexVal >= 0 && indexVal < cur.GameProfiles.Num())
				idx = indexVal;
		}
		else
		{
			for (int i = 0; i < cur.GameProfiles.Num(); i++)
			{
				if (GameProfilePathEquals(*cur.GameProfiles[i].GamePath, newPath.c_str()))
				{
					idx = i;
					break;
				}
			}
		}
		if (idx < 0)
		{
			CompleteError(req, "startup: saved game directory not found");
			return;
		}
		dlg->SelectSavedProfile(idx);
		CompleteOk(req, BuildStartupJson(dlg));
		return;
	}

	CStartupSettings& o = dlg->GetOptions();
	if (hasIndex)
	{
		CompleteError(req, "startup: index is only valid for select_saved");
		return;
	}
	if (hasPath)
	{
		// Apply the folder first (loads its saved game/AES profile and runs
		// auto-detection), then apply explicitly supplied fields on top so a
		// combined call is not clobbered by saved profile values.
		dlg->OnGamePathEdited(newPath.c_str());
	}
	if (hasAesUrl) o.AesKeyUrl = newAesUrl.c_str();
	if (hasGame)
	{
		dlg->GetSelectedGameRef() = gameEnum;
		dlg->GetOverrideRef() = true;
	}
	if (hasOverride) dlg->GetOverrideRef() = overrideValue;
	for (auto it = flagVals.begin(); it != flagVals.end(); ++it)
	{
		const std::string& key = it->first;
		bool bval = it->second;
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
	}
	if (hasPlatform) o.Platform = platformVal;
	if (hasCompression) o.PackageCompression = compressionVal;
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

static std::string JsonFloat(float v)
{
	if (!(v == v) || v > 1e30f || v < -1e30f) return "0";
	char buf[64];
	snprintf(buf, sizeof(buf), "%.6g", (double)v);
	return std::string(buf);
}

static int GetSkelLodCount(CSkelMeshViewer* skel)
{
	if (!skel || !skel->GetMesh()) return 0;
	return skel->GetMesh()->Lods.Num();
}

static int GetStatLodCount(CStatMeshViewer* stat)
{
	if (!stat || !stat->GetStaticMesh()) return 0;
	return stat->GetStaticMesh()->Lods.Num();
}

static int GetMeshLodIndex(CMeshViewer* mesh)
{
	if (!mesh) return 0;
	if (CSkelMeshViewer* skel = mesh->AsSkelMeshViewer())
	{
		CSkelMeshInstance* inst = skel->GetSkelInst();
		return inst ? inst->LodIndex : 0;
	}
	if (CStatMeshViewer* stat = mesh->AsStatMeshViewer())
	{
		CStatMeshInstance* inst = static_cast<CStatMeshInstance*>(stat->Inst);
		return inst ? inst->LodNum : 0;
	}
	return 0;
}

static int GetMeshUvIndex(CMeshViewer* mesh)
{
	if (!mesh) return 0;
	if (CSkelMeshViewer* skel = mesh->AsSkelMeshViewer())
	{
		CSkelMeshInstance* inst = skel->GetSkelInst();
		return inst ? inst->UVIndex : 0;
	}
	if (CStatMeshViewer* stat = mesh->AsStatMeshViewer())
	{
		CStatMeshInstance* inst = static_cast<CStatMeshInstance*>(stat->Inst);
		return inst ? inst->UVIndex : 0;
	}
	return 0;
}

static int GetMeshUvCount(CMeshViewer* mesh, int lodIndex)
{
	if (!mesh) return 0;
	if (CSkelMeshViewer* skel = mesh->AsSkelMeshViewer())
	{
		CSkeletalMesh* m = skel->GetMesh();
		if (!m || lodIndex < 0 || lodIndex >= m->Lods.Num()) return 0;
		return m->Lods[lodIndex].NumTexCoords;
	}
	if (CStatMeshViewer* stat = mesh->AsStatMeshViewer())
	{
		CStaticMesh* m = stat->GetStaticMesh();
		if (!m || lodIndex < 0 || lodIndex >= m->Lods.Num()) return 0;
		return m->Lods[lodIndex].NumTexCoords;
	}
	return 0;
}

static bool SetMeshLodIndex(CMeshViewer* mesh, int index)
{
	if (!mesh) return false;
	if (CSkelMeshViewer* skel = mesh->AsSkelMeshViewer())
	{
		int count = GetSkelLodCount(skel);
		if (count <= 0 || index < 0 || index >= count) return false;
		CSkelMeshInstance* inst = skel->GetSkelInst();
		if (!inst) return false;
		inst->LodIndex = index;
		if (GetMeshUvCount(mesh, index) <= inst->UVIndex) inst->UVIndex = 0;
		return true;
	}
	if (CStatMeshViewer* stat = mesh->AsStatMeshViewer())
	{
		int count = GetStatLodCount(stat);
		if (count <= 0 || index < 0 || index >= count) return false;
		CStatMeshInstance* inst = static_cast<CStatMeshInstance*>(stat->Inst);
		if (!inst) return false;
		inst->LodNum = index;
		if (GetMeshUvCount(mesh, index) <= inst->UVIndex) inst->UVIndex = 0;
		return true;
	}
	return false;
}

static bool SetMeshUvIndex(CMeshViewer* mesh, int index)
{
	if (!mesh) return false;
	int lod = GetMeshLodIndex(mesh);
	int count = GetMeshUvCount(mesh, lod);
	if (count <= 0 || index < 0 || index >= count) return false;
	if (CSkelMeshViewer* skel = mesh->AsSkelMeshViewer())
	{
		CSkelMeshInstance* inst = skel->GetSkelInst();
		if (!inst) return false;
		inst->UVIndex = index;
		return true;
	}
	if (CStatMeshViewer* stat = mesh->AsStatMeshViewer())
	{
		CStatMeshInstance* inst = static_cast<CStatMeshInstance*>(stat->Inst);
		if (!inst) return false;
		inst->UVIndex = index;
		return true;
	}
	return false;
}

static std::string BuildViewerJson()
{
	CObjectViewer* viewer = GApplication.Viewer;
	if (!viewer) return "null";
	CSkelMeshViewer* skel = viewer->AsSkelMeshViewer();
	CStatMeshViewer* stat = viewer->AsStatMeshViewer();
	CMaterialViewer* mat = viewer->AsMaterialViewer();
	CMeshViewer* mesh = viewer->AsMeshViewer();
	const char* kind = "object";
	if (mat) kind = "material";
	else if (skel) kind = "skel";
	else if (stat) kind = "static";
	else if (mesh) kind = "vert";

	std::string objName, objClass;
	const UObject* obj = viewer->Object;
	if (obj)
	{
		if (obj->Name) objName = obj->Name;
		const char* cls = obj->GetClassName();
		if (cls) objClass = cls;
	}

	int lodCount = 0, lodIndex = 0, uvCount = 0, uvIndex = 0;
	if (skel) { lodCount = GetSkelLodCount(skel); lodIndex = GetMeshLodIndex(mesh); }
	else if (stat) { lodCount = GetStatLodCount(stat); lodIndex = GetMeshLodIndex(mesh); }
	uvCount = GetMeshUvCount(mesh, lodIndex);
	uvIndex = GetMeshUvIndex(mesh);

	bool wireframe = false, showNormals = false, showInfluences = false, vertexColors = false, materialIds = false;
	if (mesh)
	{
		wireframe = mesh->Wireframe;
		showNormals = (mesh->DrawFlags & DF_SHOW_NORMALS) != 0;
		showInfluences = (mesh->DrawFlags & DF_SHOW_INFLUENCES) != 0;
		if (mesh->Inst)
		{
			vertexColors = mesh->Inst->bVertexColors;
			materialIds = CMeshInstance::bColorMaterials;
		}
	}

	float yaw = 0, pitch = 0, roll = 0;
	GetCameraRotation(yaw, pitch, roll);
	float camDist = GetCameraDistance();
	float camFov = GetCameraFOV();
	CVec3 camTarget = GetCameraTarget();

	std::string out = "{";
	out += "\"object_name\":" + JsonString(objName) + ",";
	out += "\"object_class\":" + JsonString(objClass) + ",";
	out += "\"viewer_kind\":" + JsonString(kind) + ",";
	out += "\"packages\":[";
	int pkgCount = GFullyLoadedPackages.Num();
	if (pkgCount > 50) pkgCount = 50;
	for (int i = 0; i < pkgCount; i++)
	{
		if (i) out += ",";
		if (GFullyLoadedPackages[i]) out += JsonString(*GFullyLoadedPackages[i]->GetFilename());
		else out += "\"\"";
	}
	out += "],";
	out += "\"lod_count\":" + std::to_string(lodCount) + ",";
	out += "\"lod_index\":" + std::to_string(lodIndex) + ",";
	out += "\"uv_count\":" + std::to_string(uvCount) + ",";
	out += "\"uv_index\":" + std::to_string(uvIndex) + ",";
	out += "\"wireframe\":" + JsonBool(wireframe) + ",";
	out += "\"show_normals\":" + JsonBool(showNormals) + ",";
	out += "\"show_influences\":" + JsonBool(showInfluences) + ",";
	out += "\"vertex_colors\":" + JsonBool(vertexColors) + ",";
	out += "\"material_ids\":" + JsonBool(materialIds) + ",";
	out += "\"layout_mode\":" + std::to_string(CMeshViewer::LayoutMode) + ",";
	out += "\"model_spacing\":" + JsonFloat(CMeshViewer::ModelSpacing) + ",";
	out += "\"appended_mesh_count\":" + std::to_string(CMeshViewer::GetAppendedMeshCount()) + ",";
	out += "\"skeleton\":{";
	out += "\"show_skel\":" + std::to_string(skel ? skel->ShowSkel : 0);
	out += ",\"show_labels\":" + JsonBool(skel ? skel->ShowLabels : false);
	out += ",\"show_attach\":" + JsonBool(skel ? skel->ShowAttach : false);
	out += "},";
	out += "\"animation\":";
	if (skel)
	{
		const CAnimSet* animSet = skel->GetActiveAnimSet();
		CSkelMeshInstance* inst = skel->GetSkelInst();
		int count = animSet ? animSet->Sequences.Num() : 0;
		int selected = skel->AnimIndex;
		const CAnimSequence* cur = inst ? inst->GetAnim(0) : NULL;
		std::string setName;
		if (animSet && animSet->OriginalAnim && animSet->OriginalAnim->Name) setName = animSet->OriginalAnim->Name;
		std::string selName;
		if (animSet && selected >= 0 && selected < count && animSet->Sequences[selected]) selName = *animSet->Sequences[selected]->Name;
		out += "{";
		out += "\"anim_set_name\":" + JsonString(setName) + ",";
		out += "\"count\":" + std::to_string(count) + ",";
		out += "\"names\":[";
		int nameCount = count > 200 ? 200 : count;
		for (int i = 0; i < nameCount; i++)
		{
			if (i) out += ",";
			const CAnimSequence* seq = animSet->Sequences[i];
			out += JsonString(seq ? *seq->Name : "");
		}
		out += "],";
		out += "\"selected_index\":" + std::to_string(selected) + ",";
		out += "\"selected_name\":" + JsonString(selName) + ",";
		out += "\"frame\":" + JsonFloat(inst ? inst->GetAnimFrame(0) : 0.0f) + ",";
		out += "\"num_frames\":" + std::to_string(cur ? cur->NumFrames : 0) + ",";
		out += "\"rate\":" + JsonFloat(cur ? cur->Rate : 0.0f) + ",";
		out += "\"playing\":" + JsonBool(inst ? inst->GetAnimRate(0) != 0.0f : false) + ",";
		out += "\"loop\":" + JsonBool(ViewerUI::GetAnimLoop()) + ",";
		out += "\"speed\":" + JsonFloat(ViewerUI::GetAnimSpeed());
		out += "}";
	}
	else
	{
		out += "null";
	}
	out += ",";
	out += "\"camera\":{";
	out += "\"yaw\":" + JsonFloat(yaw) + ",";
	out += "\"pitch\":" + JsonFloat(pitch) + ",";
	out += "\"roll\":" + JsonFloat(roll) + ",";
	out += "\"distance\":" + JsonFloat(camDist) + ",";
	out += "\"fov\":" + JsonFloat(camFov) + ",";
	out += "\"mode\":" + std::to_string(GCameraMode) + ",";
	out += "\"target_x\":" + JsonFloat(camTarget.X) + ",";
	out += "\"target_y\":" + JsonFloat(camTarget.Y) + ",";
	out += "\"target_z\":" + JsonFloat(camTarget.Z);
	out += "},";
	out += "\"lighting\":{";
	out += "\"mode\":" + std::to_string(GLightingMode) + ",";
	out += "\"intensity\":" + JsonFloat(GLightIntensity) + ",";
	out += "\"yaw\":" + JsonFloat(GLightYaw) + ",";
	out += "\"pitch\":" + JsonFloat(GLightPitch);
	out += "},";
	out += "\"ui\":{";
	out += "\"visible\":" + JsonBool(ViewerUI::IsVisible()) + ",";
	out += "\"inspector_visible\":" + JsonBool(ViewerUI::IsInspectorVisible()) + ",";
	out += "\"inspector_tab\":" + std::to_string(ViewerUI::GetActiveInspectorTab()) + ",";
	out += "\"anim_panel_visible\":" + JsonBool(ViewerUI::IsAnimPanelVisible()) + ",";
	out += "\"anim_table_expanded\":" + JsonBool(ViewerUI::IsAnimTableExpanded()) + ",";
	out += "\"anim_filter\":" + JsonString(ViewerUI::GetAnimSearchFilter()) + ",";
	out += "\"anim_filter_type\":" + std::to_string(ViewerUI::GetAnimFilterType()) + ",";
	out += "\"fps_hud_visible\":" + JsonBool(ViewerUI::IsFPSCounterVisible());
	out += "}";
	out += "}";
	return out;
}

static void HandleViewerOp(const std::shared_ptr<AutomationRequest>& req)
{
	const std::map<std::string, std::string>& params = req->params;
	std::string action;
	if (!GetParamString(params, "action", action) || action.empty())
	{
		CompleteError(req, "viewer requires action");
		return;
	}
	auto requireFloat = [&](const char* key, float& out) -> bool
	{
		if (!GetParamFloat(params, key, out)) { CompleteError(req, std::string("viewer: missing/invalid numeric field ") + key); return false; }
		return true;
	};
	auto optionalFloat = [&](const char* key, float& out, bool& present) -> bool
	{
		present = params.find(key) != params.end();
		if (!present) return true;
		if (!GetParamFloat(params, key, out)) { CompleteError(req, std::string("viewer: invalid numeric field ") + key); return false; }
		return true;
	};
	auto requireBool = [&](const char* key, bool& out) -> bool
	{
		auto it = params.find(key);
		if (it == params.end()) { CompleteError(req, std::string("viewer: missing boolean field ") + key); return false; }
		if (!ParseBoolValue(it->second, out)) { CompleteError(req, std::string("viewer: invalid boolean field ") + key); return false; }
		return true;
	};
	auto parseMode01 = [&](const char* key, const char* name0, const char* name1, int& out) -> bool
	{
		auto it = params.find(key);
		if (it == params.end()) { CompleteError(req, std::string("viewer: missing field ") + key); return false; }
		std::string v = LowerTrim(it->second);
		if (v == name0 || v == "0") { out = 0; return true; }
		if (v == name1 || v == "1") { out = 1; return true; }
		CompleteError(req, std::string("viewer: invalid value for ") + key);
		return false;
	};
	CObjectViewer* viewer = GApplication.Viewer;
	CMeshViewer* meshViewer = viewer ? viewer->AsMeshViewer() : NULL;
	CSkelMeshViewer* skelViewer = viewer ? viewer->AsSkelMeshViewer() : NULL;

	if (action == "next_model" || action == "prev_model")
	{
		if (!viewer) { CompleteError(req, "viewer: no model viewer is open"); return; }
		TRY {
			GApplication.CycleModel(action == "next_model" ? 1 : -1);
		} CATCH {
			GError.Reset();
			CompleteError(req, "viewer: model cycling failed");
			return;
		}
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_set")
	{
		float yaw, pitch, roll, dist;
		bool hasYaw, hasPitch, hasRoll, hasDist;
		if (!optionalFloat("yaw", yaw, hasYaw)) return;
		if (!optionalFloat("pitch", pitch, hasPitch)) return;
		if (!optionalFloat("roll", roll, hasRoll)) return;
		if (!optionalFloat("distance", dist, hasDist)) return;
		if (!hasYaw && !hasPitch && !hasRoll && !hasDist)
		{
			CompleteError(req, "viewer: camera_set requires at least one of yaw, pitch, roll, distance");
			return;
		}
		float cy, cp, cr;
		GetCameraRotation(cy, cp, cr);
		SetCameraAngles(hasYaw ? yaw : cy, hasPitch ? pitch : cp, hasRoll ? roll : cr);
		if (hasDist) SetCameraDistance(dist);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_orbit")
	{
		float yd, pd;
		if (!requireFloat("yaw_delta", yd) || !requireFloat("pitch_delta", pd)) return;
		MoveCamera(yd, pd, 0, 0, 0);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_zoom")
	{
		float delta;
		if (!requireFloat("delta", delta)) return;
		MoveCamera(0, 0, delta, 0, 0);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_pan")
	{
		float dx, dy;
		if (!requireFloat("dx", dx) || !requireFloat("dy", dy)) return;
		MoveCamera(0, 0, 0, dx, dy);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_focus")
	{
		FocusCameraOnPoint(GApplication.GetTrackedObjectOrigin());
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_reset")
	{
		ResetView();
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_set_mode")
	{
		int mode = 0;
		if (!parseMode01("mode", "free", "orbit", mode)) return;
		SetCameraMode(mode);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "camera_set_fov")
	{
		float fov;
		if (!requireFloat("fov", fov)) return;
		if (fov < 10.0f || fov > 120.0f) { CompleteError(req, "viewer: fov out of range (10..120)"); return; }
		SetCameraFOV(fov);
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "light_set")
	{
		bool any = false;
		auto mit = params.find("mode");
		if (mit != params.end())
		{
			std::string v = LowerTrim(mit->second);
			if (v == "unlit" || v == "0") GLightingMode = LIGHTING_UNLIT;
			else if (v == "studio" || v == "1") GLightingMode = LIGHTING_STUDIO;
			else if (v == "sunlight" || v == "2") GLightingMode = LIGHTING_SUNLIGHT;
			else if (v == "headlamp" || v == "3") GLightingMode = LIGHTING_HEADLAMP;
			else { CompleteError(req, "viewer: invalid lighting mode"); return; }
			any = true;
		}
		float val; bool present;
		if (!optionalFloat("intensity", val, present)) return;
		if (present) { GLightIntensity = val < 0 ? 0 : (val > 3 ? 3 : val); any = true; }
		if (!optionalFloat("yaw", val, present)) return;
		if (present) { GLightYaw = val; any = true; }
		if (!optionalFloat("pitch", val, present)) return;
		if (present) { GLightPitch = val < -85 ? -85 : (val > 85 ? 85 : val); any = true; }
		if (!any) { CompleteError(req, "viewer: light_set requires at least one of mode, intensity, yaw, pitch"); return; }
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "light_reset")
	{
		GLightingMode = LIGHTING_UNLIT;
		GLightIntensity = 1.0f;
		GLightYaw = 45.0f;
		GLightPitch = 35.0f;
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "set_wireframe" || action == "toggle_wireframe" || action == "toggle_normals" ||
		action == "toggle_vertex_colors" || action == "toggle_material_ids" || action == "toggle_bone_labels" ||
		action == "toggle_sockets" || action == "cycle_skeleton" || action == "set_skeleton" ||
		action == "toggle_influences" || action == "cycle_lod" || action == "set_lod" ||
		action == "cycle_uv" || action == "set_uv" || action == "set_mesh_layout")
	{
		if (!meshViewer) { CompleteError(req, "viewer: no mesh viewer is open"); return; }
		if (action == "set_wireframe")
		{
			bool v; if (!requireBool("value", v)) return;
			meshViewer->Wireframe = v;
		}
		else if (action == "toggle_wireframe") meshViewer->Wireframe = !meshViewer->Wireframe;
		else if (action == "toggle_normals") meshViewer->DrawFlags ^= DF_SHOW_NORMALS;
		else if (action == "toggle_vertex_colors")
		{
			if (!meshViewer->Inst) { CompleteError(req, "viewer: no mesh instance"); return; }
			meshViewer->Inst->bVertexColors = !meshViewer->Inst->bVertexColors;
		}
		else if (action == "toggle_material_ids")
		{
			if (!meshViewer->Inst) { CompleteError(req, "viewer: no mesh instance"); return; }
			meshViewer->Inst->bColorMaterials = !meshViewer->Inst->bColorMaterials;
		}
		else if (action == "toggle_bone_labels")
		{
			if (!skelViewer) { CompleteError(req, "viewer: no skeletal mesh viewer"); return; }
			skelViewer->ShowLabels = !skelViewer->ShowLabels;
		}
		else if (action == "toggle_sockets")
		{
			if (!skelViewer) { CompleteError(req, "viewer: no skeletal mesh viewer"); return; }
			skelViewer->ShowAttach = !skelViewer->ShowAttach;
		}
		else if (action == "cycle_skeleton")
		{
			if (!skelViewer) { CompleteError(req, "viewer: no skeletal mesh viewer"); return; }
			skelViewer->ShowSkel = (skelViewer->ShowSkel + 1) % 3;
		}
		else if (action == "set_skeleton")
		{
			if (!skelViewer) { CompleteError(req, "viewer: no skeletal mesh viewer"); return; }
			auto it = params.find("mode");
			if (it == params.end()) { CompleteError(req, "viewer: missing field mode"); return; }
			std::string v = LowerTrim(it->second);
			int mode = -1;
			if (v == "mesh" || v == "0") mode = 0;
			else if (v == "mesh_skel" || v == "1") mode = 1;
			else if (v == "skel" || v == "2") mode = 2;
			else { CompleteError(req, "viewer: invalid skeleton mode"); return; }
			skelViewer->ShowSkel = mode;
		}
		else if (action == "toggle_influences") meshViewer->DrawFlags ^= DF_SHOW_INFLUENCES;
		else if (action == "cycle_lod")
		{
			int count = skelViewer ? GetSkelLodCount(skelViewer) : (meshViewer->AsStatMeshViewer() ? GetStatLodCount(meshViewer->AsStatMeshViewer()) : 0);
			if (count <= 0) { CompleteError(req, "viewer: no LODs available"); return; }
			int next = (GetMeshLodIndex(meshViewer) + 1) % count;
			SetMeshLodIndex(meshViewer, next);
		}
		else if (action == "set_lod")
		{
			int index;
			if (!GetParamIntChecked(params, "index", index)) { CompleteError(req, "viewer: missing/invalid index"); return; }
			if (!SetMeshLodIndex(meshViewer, index)) { CompleteError(req, "viewer: LOD index out of range"); return; }
		}
		else if (action == "cycle_uv")
		{
			int lod = GetMeshLodIndex(meshViewer);
			int count = GetMeshUvCount(meshViewer, lod);
			if (count <= 0) { CompleteError(req, "viewer: no UV channels available"); return; }
			int next = (GetMeshUvIndex(meshViewer) + 1) % count;
			SetMeshUvIndex(meshViewer, next);
		}
		else if (action == "set_uv")
		{
			int index;
			if (!GetParamIntChecked(params, "index", index)) { CompleteError(req, "viewer: missing/invalid index"); return; }
			if (!SetMeshUvIndex(meshViewer, index)) { CompleteError(req, "viewer: UV index out of range"); return; }
		}
		else if (action == "set_mesh_layout")
		{
			int mode = 0;
			if (!parseMode01("mode", "multipart", "side_by_side", mode)) return;
			float spacing = 0; bool hasSpacing;
			if (!optionalFloat("spacing", spacing, hasSpacing)) return;
			CMeshViewer::LayoutMode = mode;
			if (hasSpacing) { if (spacing < 20) spacing = 20; if (spacing > 500) spacing = 500; CMeshViewer::ModelSpacing = spacing; }
			CMeshViewer::UpdateAppendedMeshTransforms();
		}
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "anim_select" || action == "anim_play" || action == "anim_pause" || action == "anim_toggle" ||
		action == "anim_set_frame" || action == "anim_step" || action == "anim_set_speed" || action == "anim_set_loop" ||
		action == "anim_cycle" || action == "anim_export")
	{
		if (!skelViewer) { CompleteError(req, "viewer: no skeletal mesh viewer"); return; }
		const CAnimSet* animSet = skelViewer->GetActiveAnimSet();
		CSkelMeshInstance* inst = skelViewer->GetSkelInst();
		int animCount = animSet ? animSet->Sequences.Num() : 0;
		if (action == "anim_select")
		{
			int index = -1;
			auto iit = params.find("index");
			auto nit = params.find("name");
			if (iit == params.end() && nit == params.end())
			{
				CompleteError(req, "viewer: anim_select requires index or name");
				return;
			}
			if (iit != params.end())
			{
				if (!GetParamIntChecked(params, "index", index)) { CompleteError(req, "viewer: invalid index"); return; }
			}
			else
			{
				if (!animSet) { CompleteError(req, "viewer: no animations loaded"); return; }
				for (int i = 0; i < animCount; i++)
				{
					const CAnimSequence* seq = animSet->Sequences[i];
					if (seq && !stricmp(*seq->Name, nit->second.c_str())) { index = i; break; }
				}
			}
			if (index < 0 || index >= animCount || !animSet)
			{
				CompleteError(req, "viewer: animation not found");
				return;
			}
			skelViewer->SelectAnim(index);
			if (ViewerUI::IsAnimPlaying()) skelViewer->PlayCurrentAnim(ViewerUI::GetAnimLoop(), ViewerUI::GetAnimSpeed());
			CompleteOk(req, std::string("{\"ok\":true,\"index\":") + std::to_string(index) + "}");
			return;
		}
		if (action == "anim_play")
		{
			bool loop = ViewerUI::GetAnimLoop();
			float speed = ViewerUI::GetAnimSpeed();
			auto lit = params.find("loop");
			if (lit != params.end() && !ParseBoolValue(lit->second, loop)) { CompleteError(req, "viewer: invalid loop"); return; }
			bool hasSpeed;
			if (!optionalFloat("speed", speed, hasSpeed)) return;
			if (hasSpeed && speed <= 0) { CompleteError(req, "viewer: invalid speed"); return; }
			if (animCount <= 0) { CompleteError(req, "viewer: no animations loaded"); return; }
			if (skelViewer->AnimIndex < 0) skelViewer->SelectAnim(0);
			ViewerUI::PlayAnimation(loop, speed);
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_pause") { ViewerUI::PauseAnimation(); CompleteOk(req, "{\"ok\":true}"); return; }
		if (action == "anim_toggle")
		{
			if (ViewerUI::IsAnimPlaying()) ViewerUI::PauseAnimation();
			else ViewerUI::PlayAnimation(ViewerUI::GetAnimLoop(), ViewerUI::GetAnimSpeed());
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_set_frame")
		{
			float frame;
			if (!requireFloat("frame", frame)) return;
			const CAnimSequence* seq = inst ? inst->GetAnim(0) : NULL;
			float maxFrame = (seq && seq->NumFrames > 0) ? (float)(seq->NumFrames - 1) : 0.0f;
			if (frame < 0) frame = 0;
			if (frame > maxFrame) frame = maxFrame;
			ViewerUI::StopPlayback();
			skelViewer->SetAnimFrame(frame);
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_step")
		{
			float delta;
			if (!requireFloat("delta", delta)) return;
			ViewerUI::ScrubAnim(delta);
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_set_speed")
		{
			float speed;
			if (!requireFloat("speed", speed)) return;
			if (speed <= 0) { CompleteError(req, "viewer: speed must be > 0"); return; }
			ViewerUI::SetAnimSpeed(speed);
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_set_loop")
		{
			bool v; if (!requireBool("value", v)) return;
			ViewerUI::SetAnimLoop(v);
			if (ViewerUI::IsAnimPlaying()) skelViewer->PlayCurrentAnim(v, ViewerUI::GetAnimSpeed());
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_cycle")
		{
			float delta;
			if (!requireFloat("delta", delta)) return;
			ViewerUI::CycleAnim((int)delta);
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
		if (action == "anim_export")
		{
			int index;
			if (!GetParamIntChecked(params, "index", index)) { CompleteError(req, "viewer: missing/invalid index"); return; }
			if (index < 0 || index >= animCount) { CompleteError(req, "viewer: animation index out of range"); return; }
			TRY { skelViewer->ExportAnimation(index); } CATCH { GError.Reset(); CompleteError(req, "viewer: animation export failed"); return; }
			CompleteOk(req, "{\"ok\":true}");
			return;
		}
	}
	if (action == "viewer_ui_set_visible" || action == "inspector_set_visible" || action == "inspector_set_tab" ||
		action == "anim_panel_set_visible" || action == "anim_panel_set_expanded" || action == "anim_filter_set" ||
		action == "anim_filter_type_set" || action == "fps_hud_set")
	{
		if (action == "viewer_ui_set_visible") { bool v; if (!requireBool("value", v)) return; ViewerUI::SetVisible(v); }
		else if (action == "inspector_set_visible") { bool v; if (!requireBool("value", v)) return; ViewerUI::SetInspectorVisible(v); }
		else if (action == "anim_panel_set_visible") { bool v; if (!requireBool("value", v)) return; ViewerUI::SetAnimPanelVisible(v); }
		else if (action == "anim_panel_set_expanded") { bool v; if (!requireBool("value", v)) return; ViewerUI::SetAnimTableExpanded(v); }
		else if (action == "fps_hud_set") { bool v; if (!requireBool("value", v)) return; ViewerUI::SetFPSCounterVisible(v); }
		else if (action == "inspector_set_tab")
		{
			auto it = params.find("tab");
			if (it == params.end()) { CompleteError(req, "viewer: missing field tab"); return; }
			std::string v = LowerTrim(it->second);
			int tab = -1;
			if (v == "view" || v == "0") tab = 0;
			else if (v == "mesh" || v == "1") tab = 1;
			else if (v == "shading" || v == "2") tab = 2;
			else if (v == "materials" || v == "3") tab = 3;
			else if (v == "stats" || v == "4") tab = 4;
			else if (v == "weapons" || v == "5") tab = 5;
			else { CompleteError(req, "viewer: invalid inspector tab"); return; }
			ViewerUI::SetActiveInspectorTab(tab);
		}
		else if (action == "anim_filter_set")
		{
			auto it = params.find("text");
			if (it == params.end()) { CompleteError(req, "viewer: missing field text"); return; }
			ViewerUI::SetAnimSearchFilter(it->second.c_str());
		}
		else if (action == "anim_filter_type_set")
		{
			int type;
			if (!GetParamIntChecked(params, "type", type) || type < 0 || type > 2) { CompleteError(req, "viewer: invalid filter type"); return; }
			ViewerUI::SetAnimFilterType(type);
		}
		CompleteOk(req, "{\"ok\":true}");
		return;
	}
	if (action == "export")
	{
		if (!viewer) { CompleteError(req, "viewer: no model viewer is open"); return; }
		std::string format, outDir;
		if (!GetParamString(params, "format", format) || format.empty()) { CompleteError(req, "viewer: export requires format"); return; }
		GetParamString(params, "out_dir", outDir);
		FString err;
		bool ok = UIMenuBar::ExportViewedModelAuto(viewer, format.c_str(), outDir.empty() ? NULL : outDir.c_str(), err);
		if (!ok) { CompleteError(req, *err ? *err : "export failed"); return; }
		std::string objName = (viewer->Object && viewer->Object->Name) ? viewer->Object->Name : "";
		CompleteOk(req, "{\"exported\":true,\"format\":" + JsonString(format) + ",\"object\":" + JsonString(objName) + "}");
		return;
	}
	CompleteError(req, "unknown viewer action: " + action);
}

static bool ParseMeshFormatValue(const std::string& raw, EExportMeshFormat& out)
{
	std::string v = LowerTrim(raw);
	if (v == "psk" || v == "0") { out = EExportMeshFormat::psk; return true; }
	if (v == "md5" || v == "1") { out = EExportMeshFormat::md5; return true; }
	if (v == "gltf" || v == "2") { out = EExportMeshFormat::gltf; return true; }
	if (v == "uemodel" || v == "3") { out = EExportMeshFormat::uemodel; return true; }
	return false;
}

static bool ParseTextureFormatValue(const std::string& raw, ETextureExportFormat& out)
{
	std::string v = LowerTrim(raw);
	if (v == "tga" || v == "0") { out = ETextureExportFormat::tga; return true; }
	if (v == "tga_uncomp" || v == "1") { out = ETextureExportFormat::tga_uncomp; return true; }
	if (v == "png" || v == "2") { out = ETextureExportFormat::png; return true; }
	return false;
}

static std::string BuildSettingsJson(UISettingsDialog* dlg)
{
	if (!dlg) return "null";
	const CUmodelSettings& o = dlg->GetOptions();
	const char* kind = "full";
	if (dlg->GetKind() == UISettingsDialog::OPT_Export) kind = "export";
	else if (dlg->GetKind() == UISettingsDialog::OPT_Save) kind = "save";
	std::string out = "{";
	out += "\"kind\":" + JsonString(kind) + ",";
	out += "\"show_export_options\":" + JsonBool(o.bShowExportOptions) + ",";
	out += "\"show_save_options\":" + JsonBool(o.bShowSaveOptions) + ",";
	out += "\"export\":{";
	out += "\"path\":" + JsonString(*o.Export.ExportPath) + ",";
	out += "\"dds_texture\":" + JsonBool(o.Export.ExportDdsTexture) + ",";
	out += "\"skeletal_mesh_format\":" + std::to_string((int)o.Export.SkeletalMeshFormat) + ",";
	out += "\"static_mesh_format\":" + std::to_string((int)o.Export.StaticMeshFormat) + ",";
	out += "\"texture_format\":" + std::to_string((int)o.Export.TextureFormat) + ",";
	out += "\"mesh_lods\":" + JsonBool(o.Export.ExportMeshLods) + ",";
	out += "\"uncooked\":" + JsonBool(o.Export.SaveUncooked) + ",";
	out += "\"groups\":" + JsonBool(o.Export.SaveGroups) + ",";
	out += "\"dont_overwrite\":" + JsonBool(o.Export.DontOverwriteFiles) + ",";
	out += "\"materials\":" + JsonBool(o.Export.ExportMaterials) + ",";
	out += "\"mesh_only\":" + JsonBool(o.Export.ExportMeshOnly) + ",";
	out += "\"flat_export\":" + JsonBool(o.Export.FlatExport) + ",";
	out += "\"compress_uemodel\":" + JsonBool(o.Export.CompressUEModel);
	out += "},";
	out += "\"save_packages\":{";
	out += "\"path\":" + JsonString(*o.SavePackages.SavePath) + ",";
	out += "\"keep_directory_structure\":" + JsonBool(o.SavePackages.KeepDirectoryStructure);
	out += "}";
	out += "}";
	return out;
}

static std::string BuildProgressJson(UIProgressDialog* dlg)
{
	if (!dlg) return "null";
	std::string out = "{";
	out += "\"title\":" + JsonString(dlg->GetTitle()) + ",";
	out += "\"description\":" + JsonString(dlg->GetDescription()) + ",";
	out += "\"current_package\":" + JsonString(dlg->GetCurrentPackage()) + ",";
	out += "\"current_index\":" + std::to_string(dlg->GetCurrentIndex()) + ",";
	out += "\"total_items\":" + std::to_string(dlg->GetTotalItems()) + ",";
	out += "\"cancelled\":" + JsonBool(dlg->IsCancelled());
	out += "}";
	return out;
}

static void HandleOpenSettingsRequest(const std::shared_ptr<AutomationRequest>& req)
{
	if (!gScreens.empty() && gScreens.back() == "settings")
	{
		CompleteOk(req, "{\"scheduled\":false,\"already_open\":true}");
		return;
	}
	UIManager::DeferShowOptionsDialog();
	CompleteOk(req, "{\"scheduled\":true}");
}

static void HandleSettingsOp(const std::shared_ptr<AutomationRequest>& req)
{
	UISettingsDialog* dlg = UISettingsDialog::GetActive();
	if (!dlg)
	{
		CompleteError(req, "settings dialog is not active");
		return;
	}
	const std::map<std::string, std::string>& params = req->params;
	std::string action;
	if (!GetParamString(params, "action", action) || action.empty())
	{
		CompleteError(req, "settings requires action");
		return;
	}
	if (action == "confirm") { dlg->AutoConfirm(); CompleteOk(req, "{\"ok\":true}"); return; }
	if (action == "cancel") { dlg->AutoCancel(); CompleteOk(req, "{\"ok\":true}"); return; }
	if (action != "set")
	{
		CompleteError(req, "unknown settings action: " + action);
		return;
	}
	static const char* known[] = {
		"op", "action", "export_path", "dds", "skel_format", "static_format", "texture_format",
		"mesh_lods", "uncooked", "groups", "no_overwrite", "materials", "mesh_only",
		"flat_export", "flat", "compress_uemodel", "save_path", "keep_structure"
	};
	for (auto it = params.begin(); it != params.end(); ++it)
	{
		bool ok = false;
		for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) if (it->first == known[i]) { ok = true; break; }
		if (!ok) { CompleteError(req, "settings: unknown field " + it->first); return; }
	}

	// Validate and parse every supplied field before mutating the dialog.
	std::string newExportPath, newSavePath;
	bool hasExportPath = false, hasSavePath = false;
	EExportMeshFormat skelFmt = EExportMeshFormat::psk;
	EExportMeshFormat staticFmt = EExportMeshFormat::psk;
	bool hasSkelFmt = false, hasStaticFmt = false;
	ETextureExportFormat texFmt = ETextureExportFormat::tga;
	bool hasTexFmt = false;
	std::map<std::string, bool> boolVals;
	for (auto it = params.begin(); it != params.end(); ++it)
	{
		const std::string& key = it->first;
		const std::string& val = it->second;
		if (key == "op" || key == "action") continue;
		if (key == "export_path") { newExportPath = val; hasExportPath = true; continue; }
		if (key == "save_path") { newSavePath = val; hasSavePath = true; continue; }
		if (key == "skel_format" || key == "static_format")
		{
			EExportMeshFormat fmt;
			if (!ParseMeshFormatValue(val, fmt)) { CompleteError(req, "settings: invalid " + key); return; }
			if (key == "skel_format") { skelFmt = fmt; hasSkelFmt = true; }
			else { staticFmt = fmt; hasStaticFmt = true; }
			continue;
		}
		if (key == "texture_format")
		{
			ETextureExportFormat fmt;
			if (!ParseTextureFormatValue(val, fmt)) { CompleteError(req, "settings: invalid texture_format"); return; }
			texFmt = fmt;
			hasTexFmt = true;
			continue;
		}
		bool bval = false;
		if (!ParseBoolValue(val, bval)) { CompleteError(req, "settings: invalid boolean for " + key); return; }
		boolVals[key] = bval;
	}

	CUmodelSettings& o = dlg->GetOptions();
	if (hasExportPath) o.Export.SetPath(newExportPath.c_str());
	if (hasSavePath) o.SavePackages.SetPath(newSavePath.c_str());
	if (hasSkelFmt) o.Export.SkeletalMeshFormat = skelFmt;
	if (hasStaticFmt) o.Export.StaticMeshFormat = staticFmt;
	if (hasTexFmt) o.Export.TextureFormat = texFmt;
	for (auto it = boolVals.begin(); it != boolVals.end(); ++it)
	{
		const std::string& key = it->first;
		bool bval = it->second;
		if (key == "dds") o.Export.ExportDdsTexture = bval;
		else if (key == "mesh_lods") o.Export.ExportMeshLods = bval;
		else if (key == "uncooked") o.Export.SaveUncooked = bval;
		else if (key == "groups") o.Export.SaveGroups = bval;
		else if (key == "no_overwrite") o.Export.DontOverwriteFiles = bval;
		else if (key == "materials") o.Export.ExportMaterials = bval;
		else if (key == "mesh_only") o.Export.ExportMeshOnly = bval;
		else if (key == "flat_export" || key == "flat") o.Export.FlatExport = bval;
		else if (key == "compress_uemodel") o.Export.CompressUEModel = bval;
		else if (key == "keep_structure") o.SavePackages.KeepDirectoryStructure = bval;
	}
	CompleteOk(req, BuildSettingsJson(dlg));
}

static std::string BuildStateJson()
{
	std::string mode = gScreens.empty() ? "idle" : gScreens.back();
	if (UIProgressDialog::GetActive() && UIProgressDialog::GetActive()->IsActive()) mode = "progress";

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
	out += "\"pointer_active\":" + JsonBool(gPointerActive) + ",";
	out += "\"want_capture_mouse\":" + JsonBool(wantMouse) + ",";
	out += "\"want_capture_keyboard\":" + JsonBool(wantKeyboard);
	out += "},";
	out += "\"startup\":" + BuildStartupJson(UIStartupDialog::GetActive()) + ",";
	out += "\"package_browser\":" + BuildPackageBrowserJson(UIPackageDialog::GetActive()) + ",";
	out += "\"viewer\":" + BuildViewerJson() + ",";
	out += "\"settings\":" + BuildSettingsJson(UISettingsDialog::GetActive()) + ",";
	out += "\"progress\":" + BuildProgressJson(UIProgressDialog::GetActive()) + ",";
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
	if (req->done || req->abandoned.load()) return;
	req->response = "{\"ok\":true,\"result\":" + resultJson + "}";
	req->done = true;
	req->cv.notify_all();
}

static void CompleteError(const std::shared_ptr<AutomationRequest>& req, const std::string& message)
{
	std::lock_guard<std::mutex> lock(req->mutex);
	if (req->done || req->abandoned.load()) return;
	req->response = ErrorBody(message);
	req->done = true;
	req->cv.notify_all();
}

static void AbandonRequest(const std::shared_ptr<AutomationRequest>& req)
{
	std::lock_guard<std::mutex> lock(req->mutex);
	if (req->done) return;
	req->abandoned.store(true);
	req->response = ErrorBody("app shutting down");
	req->done = true;
	req->cv.notify_all();
}

static void ProcessRequest(const std::shared_ptr<AutomationRequest>& req)
{
	if (req->abandoned.load()) return;
	if (HandleInputRequest(req)) return;
	if (req->op == "open_package_browser") { HandleOpenPackageBrowserRequest(req); return; }
	if (req->op == "startup") { HandleStartupOp(req); return; }
	if (req->op == "package_browser") { HandlePackageBrowserOp(req); return; }
	if (req->op == "viewer") { HandleViewerOp(req); return; }
	if (req->op == "open_settings") { HandleOpenSettingsRequest(req); return; }
	if (req->op == "settings") { HandleSettingsOp(req); return; }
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
			if (!gPendingScreenshot->abandoned.load())
			{
				CompleteError(gPendingScreenshot, "screenshot superseded by a newer request");
			}
			gPendingScreenshot.reset();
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
		std::lock_guard<std::mutex> lock(gActiveRequestsMutex);
		if (gShuttingDown.load())
		{
			SendHttpResponse(client, "503 Service Unavailable", ErrorBody("app shutting down"));
			return;
		}
		{
			std::lock_guard<std::mutex> qlock(gQueueMutex);
			gQueue.push_back(req);
		}
		gActiveRequests.push_back(req);
	}
	ActiveRequestScope activeScope(req);

	std::string response;
	std::string timeoutMessage;
	bool timedOut = false;
	{
		std::unique_lock<std::mutex> lock(req->mutex);
		int timeoutMs = GetRequestTimeoutMs(req->op, req->params);
		if (!req->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&req]() { return req->done; }))
		{
			req->abandoned.store(true);
			timedOut = true;
			timeoutMessage = (req->op == "screenshot")
				? "screenshot not captured: timed out waiting for a rendered frame (window minimized/hidden or app busy)"
				: "request timed out waiting for main thread";
		}
		else
		{
			response = req->response;
		}
	}
	if (timedOut)
	{
		SendHttpResponse(client, "504 Gateway Timeout", ErrorBody(timeoutMessage));
		return;
	}
	SendHttpResponse(client, "200 OK", response);
}

static void ServerThread()
{
	while (gRunning.load())
	{
		std::vector<std::shared_ptr<Connection> > finished;
		{
			std::lock_guard<std::mutex> lock(gConnectionsMutex);
			for (size_t i = 0; i < gConnections.size(); )
			{
				if (gConnections[i]->done.load())
				{
					finished.push_back(gConnections[i]);
					gConnections.erase(gConnections.begin() + (ptrdiff_t)i);
				}
				else
				{
					i++;
				}
			}
		}
		for (size_t i = 0; i < finished.size(); i++)
		{
			if (finished[i]->thread.joinable()) finished[i]->thread.join();
		}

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
				std::shared_ptr<Connection> conn(new Connection());
				conn->socket = client;
				{
					std::lock_guard<std::mutex> lock(gConnectionsMutex);
					gConnections.push_back(conn);
				}
				conn->thread = std::thread([conn]() {
					HandleConnection(conn->socket);
					conn->done.store(true);
				});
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
	gShuttingDown.store(false);
	bool wroteDiscovery = WriteDiscovery();

	GAppLogSink = &LogSink;
	if (!wroteDiscovery)
	{
		appPrintf("UIAutomation: failed to write discovery file %s\n", gDiscoveryFile.c_str());
	}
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

	std::vector<std::shared_ptr<AutomationRequest> > active;
	{
		std::lock_guard<std::mutex> lock(gActiveRequestsMutex);
		gShuttingDown.store(true);
		active.swap(gActiveRequests);
	}
	for (size_t i = 0; i < active.size(); i++) AbandonRequest(active[i]);
	{
		std::lock_guard<std::mutex> lock(gQueueMutex);
		gQueue.clear();
	}

	std::vector<std::shared_ptr<Connection> > connections;
	{
		std::lock_guard<std::mutex> lock(gConnectionsMutex);
		connections.swap(gConnections);
	}
	for (size_t i = 0; i < connections.size(); i++)
	{
		if (connections[i]->socket != INVALID_SOCKET) shutdown(connections[i]->socket, SD_BOTH);
	}
	for (size_t i = 0; i < connections.size(); i++)
	{
		if (connections[i]->thread.joinable()) connections[i]->thread.join();
	}

	gPendingScreenshot.reset();
	gInputScripts.clear();
	gPointerActive = false;
	gSynthKeyDown = 0;
	for (int i = 0; i < 3; i++) { gSynthButtons[i] = false; gButtonsSent[i] = false; }
	for (int i = 0; i < 4; i++) { gSynthMods[i] = false; gModsSent[i] = false; }

	if (GAppLogSink == &LogSink) GAppLogSink = NULL;
	RemoveDiscoveryIfOwned();
	WSACleanup();
	gScreens.clear();
	gInitialized = false;
	gShuttingDown.store(false);
}

static void ProcessRequestSafely(const std::shared_ptr<AutomationRequest>& req)
{
	TRY {
		ProcessRequest(req);
	} CATCH {
		GError.Reset();
		CompleteError(req, "internal error while processing " + req->op);
	}
}

void Pump()
{
	if (!gInitialized) return;
	static bool inPump = false;
	if (inPump) return;
	struct PumpGuard
	{
		bool& flag;
		explicit PumpGuard(bool& f) : flag(f) { flag = true; }
		~PumpGuard() { flag = false; }
	} pumpScope(inPump);
	std::deque<std::shared_ptr<AutomationRequest> > local;
	{
		std::lock_guard<std::mutex> lock(gQueueMutex);
		local.swap(gQueue);
	}
	for (size_t i = 0; i < local.size(); i++)
	{
		if (local[i]->abandoned.load()) continue;
		ProcessRequestSafely(local[i]);
	}
}

void BeforeImGuiFrame()
{
	if (!ImGui::GetCurrentContext()) return;
	ImGuiIO& io = ImGui::GetIO();

	while (!gInputScripts.empty() && gInputScripts.front().req && gInputScripts.front().req->abandoned.load())
	{
		gInputScripts.pop_front();
		if (gSynthKeyDown)
		{
			io.AddKeyEvent((ImGuiKey)gSynthKeyDown, false);
			gSynthKeyDown = 0;
		}
		for (int i = 0; i < 3; i++) gSynthButtons[i] = false;
		for (int i = 0; i < 4; i++) gSynthMods[i] = false;
	}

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
			gSynthKeyDown = step->down ? step->key : 0;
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
	if (req->abandoned.load()) return;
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

void OnRealInputEvent(const SDL_Event* evt)
{
	if (!evt) return;
	if (evt->type != SDL_MOUSEMOTION && evt->type != SDL_MOUSEBUTTONDOWN &&
	    evt->type != SDL_MOUSEBUTTONUP && evt->type != SDL_MOUSEWHEEL)
	{
		return;
	}
	if (!gInputScripts.empty()) return;
	gPointerActive = false;
	for (int i = 0; i < 3; i++) gSynthButtons[i] = false;
	for (int i = 0; i < 4; i++) gSynthMods[i] = false;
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
void OnRealInputEvent(const SDL_Event*) {}
void PushScreen(const char*) {}
void PopScreen() {}
ScreenScope::ScreenScope(const char*) {}
ScreenScope::~ScreenScope() {}
}

#endif // HAS_UI && _WIN32