#include "pch.h"
#include "framework.h"
#include "Attacker.h"
#include "AttackerDlg.h"
#include <afxrich.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

BEGIN_MESSAGE_MAP(CAttackerApp, CWinApp)
    ON_COMMAND(ID_HELP, &CWinApp::OnHelp)
END_MESSAGE_MAP()

CAttackerApp::CAttackerApp()
{
    m_dwRestartManagerSupportFlags = AFX_RESTART_MANAGER_SUPPORT_ALL_ASPECTS;
}

CAttackerApp theApp;

BOOL CAttackerApp::InitInstance()
{
    CWinApp::InitInstance();
    AfxEnableControlContainer();
    AfxInitRichEdit2();

    CAttackerDlg dlg;
    m_pMainWnd = &dlg;
    INT_PTR nResponse = dlg.DoModal();
    return FALSE;
}
