#include "HeadlessViewManager.h"

//----------------------------------------------------------------------------------------------------------------------
// Interface version functions
//----------------------------------------------------------------------------------------------------------------------
unsigned int HeadlessViewManager::GetIViewManagerVersion() const
{
	return ThisIViewManagerVersion();
}

//----------------------------------------------------------------------------------------------------------------------
// View management functions
//----------------------------------------------------------------------------------------------------------------------
bool HeadlessViewManager::OpenView(IViewPresenter& viewPresenter, bool waitToClose)
{
	// The request is accepted and discarded. Reporting failure here would make a caller
	// treat a headless build as a broken build, since a view which cannot be opened is an
	// error condition on Windows.
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessViewManager::OpenView(IViewPresenter& viewPresenter, IHierarchicalStorageNode& viewState, bool waitToClose)
{
	// The saved view state is deliberately not examined. It describes window geometry and
	// control contents, neither of which exist here.
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessViewManager::CloseView(IViewPresenter& viewPresenter, bool waitToClose)
{ }

//----------------------------------------------------------------------------------------------------------------------
void HeadlessViewManager::ShowView(IViewPresenter& viewPresenter)
{ }

//----------------------------------------------------------------------------------------------------------------------
void HeadlessViewManager::HideView(IViewPresenter& viewPresenter)
{ }

//----------------------------------------------------------------------------------------------------------------------
void HeadlessViewManager::ActivateView(IViewPresenter& viewPresenter)
{ }

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessViewManager::WaitUntilViewOpened(IViewPresenter& viewPresenter)
{
	// Returns immediately. The return value reports that the preceding open request has
	// finished being processed, which it has, not that a window exists on screen.
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessViewManager::WaitUntilViewClosed(IViewPresenter& viewPresenter)
{
	// Returns immediately. Nothing was ever opened, so there is nothing to wait on.
}
