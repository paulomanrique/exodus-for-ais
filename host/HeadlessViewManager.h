#ifndef __HEADLESSVIEWMANAGER_H__
#define __HEADLESSVIEWMANAGER_H__
#include "ExtensionInterface/ExtensionInterface.pkg"

// View manager for a build with no user interface.
//
// There are no views in a headless build, and no view is ever created, shown, or destroyed
// by this class. Every request is accepted and discarded. In particular, no view state is
// recorded: this object cannot answer questions about which views exist, because the honest
// answer is always "none", and pretending otherwise would let a caller believe it is
// holding a window that does not exist.
//
// The wait functions return immediately rather than blocking. A caller which asked for a
// view to open is waiting for an event that will never be raised, so blocking would
// deadlock the daemon.
class HeadlessViewManager :public IViewManager
{
public:
	// Interface version functions
	virtual unsigned int GetIViewManagerVersion() const;

	// View management functions
	virtual bool OpenView(IViewPresenter& viewPresenter, bool waitToClose = true);
	virtual bool OpenView(IViewPresenter& viewPresenter, IHierarchicalStorageNode& viewState, bool waitToClose = true);
	virtual void CloseView(IViewPresenter& viewPresenter, bool waitToClose = true);
	virtual void ShowView(IViewPresenter& viewPresenter);
	virtual void HideView(IViewPresenter& viewPresenter);
	virtual void ActivateView(IViewPresenter& viewPresenter);
	virtual bool WaitUntilViewOpened(IViewPresenter& viewPresenter);
	virtual void WaitUntilViewClosed(IViewPresenter& viewPresenter);
};

#endif
