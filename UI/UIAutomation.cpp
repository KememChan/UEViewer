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
	if (ImGui::GetCurrentContext())
	{
		ImGuiIO& io = ImGui::GetIO();
		dispW = io.DisplaySize.x;
		dispH = io.DisplaySize.y;
		mouseX = io.MousePos.x;
		mouseY = io.MousePos.y;
		wantMouse = io.WantCaptureMouse;
		wantKeyboard = io.WantCaptureKeyboard;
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
	out += "\"want_capture_mouse\":" + JsonBool(wantMouse) + ",";
	out += "\"want_capture_keyboard\":" + JsonBool(wantKeyboard);
	out += "},";
	out += "\"modals\":{\"about\":false,\"error\":false,\"scan\":false,\"ue4_version\":false,\"ue4_aes\":false}";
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
}

void OnFrameRendered()
{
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