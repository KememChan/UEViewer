#ifndef __UI_PROGRESS_H__
#define __UI_PROGRESS_H__

#include "Core.h"
#include "UnCore.h"
#include "UnrealPackage/PackageUtils.h"

class UIProgressDialog : public IProgressCallback
{
public:
	UIProgressDialog();
	virtual ~UIProgressDialog();

	void Show(const char* title);
	void SetDescription(const char* text);
	void CloseDialog();

	// IProgressCallback
	virtual bool Progress(const char* package, int index, int total) override;
	virtual bool Tick() override;

	bool IsCancelled() const { return bCancelled; }
	bool IsActive() const { return bActive; }
	const char* GetTitle() const { return Title; }
	const char* GetDescription() const { return Description; }
	const char* GetCurrentPackage() const { return CurrentPackage; }
	int GetCurrentIndex() const { return CurrentIndex; }
	int GetTotalItems() const { return TotalItems; }
	static UIProgressDialog* GetActive();

	// Render the progress modal within an active frame if active
	static void RenderCurrent();

protected:
	void DrawFrame();

	char Title[128];
	char Description[256];
	char CurrentPackage[256];
	int CurrentIndex;
	int TotalItems;
	int LastTick;
	int StartTime;
	bool bActive;
	bool bCancelled;
};

#endif // __UI_PROGRESS_H__
