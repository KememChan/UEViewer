#ifndef __GL_WINDOW_H__
#define __GL_WINDOW_H__


#include "Core.h"
#include "GLText.h"


/*-----------------------------------------------------------------------------
	Application class
-----------------------------------------------------------------------------*/

union SDL_Event;
struct SDL_Window;

//!! - move most 'static' code to this class
//!! - rename to CWindow (but this class has VisualizerLoop - this is global function)
class CApplication
{
public:
	CApplication();
	virtual ~CApplication();

	// Main application function
	void VisualizerLoop(const char *caption);
	bool InitWindow(const char* caption = "UE Viewer");
	bool IsWindowCreated() const;

	struct SDL_Window* GetWindow() const;
	void ResizeWindow();
	void GetWindowSize(int &x, int &y);
	void ToggleFullscreen();
	void MinimizeWindow();
	void ToggleMaximize();
	bool IsWindowMaximized() const;
	void ProcessDeferredWindowActions();
	void Exit();
	void ShutdownWindow();

	virtual void WindowCreated()
	{}
	virtual void OnInitGL()
	{}
	virtual void OnShutdownGL()
	{}
	virtual bool FilterEvent(const SDL_Event* evt)
	{
		return false;
	}
	virtual void PreDraw3D(float TimeDelta)
	{}
	virtual void Draw3D(float TimeDelta)
	{}
	virtual void DrawTexts();
	virtual void PostRender2D()
	{}
	virtual void BeforeSwap()
	{}
	virtual void ProcessKey(unsigned key, bool isDown);
	virtual bool HasTopMenuBar() const
	{
		return false;
	}
	virtual CVec3 GetTrackedObjectOrigin() const
	{
		return nullVec3;
	}
#if _WIN32
	// Win32 message hook
	virtual void WndProc(unsigned msg, unsigned long long wParam, long long lParam)
	{}
#endif

public:
	static int OnEvent(void *userdata, SDL_Event *evt);

protected:
	void Display();
	void HandleKeyDown(unsigned key, unsigned mod);

	bool		RequestingQuit;
	bool		IsHelpVisible;
	bool		IsFullscreen;
	bool		bDeferToggleMaximize;
	bool		bDeferMinimize;

	int			SavedWinWidth;			// saved window size before switching to fullscreen mode
	int			SavedWinHeight;
};

extern CApplication* GCurrentApp;

typedef void (*FModalRedrawFunc)(void* userData);
void SetActiveModalRedraw(FModalRedrawFunc func, void* userData);

void ResizeWindow(int w, int h);

void MoveCamera(float YawDelta, float PitchDelta, float DistDelta = 0, float PanX = 0, float PanY = 0);
void FocusCameraOnPoint(const CVec3 &center);
void SetDistScale(float scale);
void SetViewOffset(const CVec3 &offset);
void SetViewBounds(const CVec3 &offset, float scale);
void ResetView();
void SetCameraAngles(float yaw, float pitch, float roll = 0.0f);
void GetCameraRotation(float& yaw, float& pitch, float& roll);
CVec3 GetCameraTarget();
float GetCameraFOV();
void SetCameraFOV(float fov);
float GetCameraDistance();
void SetCameraDistance(float dist);

// camera modes and controls
enum
{
	CAMERA_MODE_FREE = 0,        // Default free camera (fixed pivot)
	CAMERA_MODE_ORBIT_OBJECT,    // Blender-like orbit & track object origin
	CAMERA_MODE_COUNT
};

extern int  GCameraMode;
void SetCameraMode(int newMode);

// viewport params
extern bool  vpInvertXAxis;
extern CVec3 viewOrigin;
extern CAxis viewAxis;

// lighting modes and controls
enum
{
	LIGHTING_UNLIT = 0,  // Pure Anime Unlit (Default)
	LIGHTING_STUDIO,     // Blender Studio HDRI
	LIGHTING_SUNLIGHT,   // Blender Outdoor Sunlight
	LIGHTING_HEADLAMP,   // Inspection Light
	LIGHTING_LAST
};

extern int   GLightingMode;
extern float GLightIntensity;
extern float GLightYaw;
extern float GLightPitch;


// Display help about particular ket, should be called from AppDisplayTexts()
#define KEY_HELP_TAB	14
void DrawKeyHelp(const char *Key, const char *Help);

/*-----------------------------------------------------------------------------
	Viewport
-----------------------------------------------------------------------------*/

namespace Viewport
{

struct Point
{
	int X;
	int Y;
};

// Viewport size
extern Point Size;

extern Point MousePos;

extern int MouseButtons;

extern int MouseButtonsDelta;

bool ProjectToScreen(const CVec3 &pos, int scr[2]);

} // namespace Viewport

/*-----------------------------------------------------------------------------
	Keyboard
-----------------------------------------------------------------------------*/

#define SPEC_KEY(x)		(SDLK_##x)
#define KEY_CTRL		0x80000000
#define KEY_SHIFT		0x40000000
#define KEY_ALT			0x20000000


#endif // __GL_WINDOW_H__
