#pragma once
#include <vector>
#include <fstream>
#include <string>
#include <afxwin.h>
#include <afxcmn.h>
#include <atlbase.h>
#include <windows.h>
#include <cmath>

// ✅ DXGI
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

struct MouseData {
    int       x;
    int       y;
    bool      isClick;
    int       clickIndex;
    DWORD     diffMs;
    CString   timeStr;
};

constexpr UINT WM_APP_ADDPOINT = WM_APP + 101;

struct PointMsg {
    int  x;
    int  y;
    BOOL isClick;
};

class CAttackerDlg : public CDialogEx
{
public:
    CAttackerDlg(CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_ATTACKERAPP_DIALOG };
#endif

protected:
    virtual void DoDataExchange(CDataExchange* pDX);
    bool MaskSelfWindowFromFrame(std::vector<BYTE>& bgra, int w, int h);
    virtual BOOL OnInitDialog();

    afx_msg void OnDestroy();
    afx_msg void OnPaint();
    afx_msg HCURSOR OnQueryDragIcon();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);

    afx_msg void OnCbnSelchangeComboAction();
    afx_msg void OnBnClickedButtonReset();
    afx_msg void OnBnClickedButtonSave();

    afx_msg LRESULT OnAddPointMsg(WPARAM wParam, LPARAM lParam);
    DECLARE_MESSAGE_MAP()

public:
    CComboBox  m_comboAction;
    CStatic    m_picDesktop;
    CListCtrl  m_listLog;
    CButton    m_btnReset;
    CButton    m_btnSave;

    static UINT PipeThread(LPVOID pParam);
    static UINT CaptureThread(LPVOID pParam);

    void PostAddPoint(int x, int y, bool bClick);



private:
    // smoothing state
    double m_smoothX;
    double m_smoothY;
    bool   m_hasSmooth;
    DWORD  m_lastAddTick;
    int    m_lastRawX;
    int    m_lastRawY;
    bool   m_hasLastRaw;
    void ClearPictureControl();   // ✅ 추가

    std::vector<BYTE> m_prevFrameBGRA;
    int m_prevW = 0;
    int m_prevH = 0;

    CRITICAL_SECTION m_csData;

    bool        m_running;
    int         m_captureInterval;
    CWinThread* m_pThread;

    CWinThread* m_pPipeThread;
    volatile LONG m_pipeStop;

    ULONGLONG m_lastFileTime;

    std::ofstream m_outputFile;
    std::vector<MouseData> m_mouseData;
    int  m_clickCounter;


    HICON m_hIcon;

    // ✅ 초기화 중 콤보 이벤트 방지
    bool m_initingUI;

    // ✅ “스텔스 캡쳐(거울 제거)” 옵션
    bool m_stealthCapture;     // true면 캡쳐 직전 잠깐 숨김
    BYTE m_prevAlpha;
    LONG m_prevExStyle;

    // ✅ DXGI Duplication 멤버
    Microsoft::WRL::ComPtr<ID3D11Device>           m_d3dDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext>    m_d3dContext;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> m_duplication;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>        m_stagingTex;
    DXGI_OUTDUPL_DESC                               m_duplDesc{};

private:
    void StartCapture();
    void StopCapture();

    void InstallHook();
    void UninstallHook();

    void AddPointData_UI(int x, int y, bool bClick);

    void RenderFrame();
    void DrawMousePath(CDC* pDC, int destW, int destH, const std::vector<MouseData>& dataSnapshot);
    void InsertLogItem(int x, int y, unsigned diff, CString timeStr, bool bClick);

    void AppendFileLog(const MouseData& md);
    static bool ParseLineToXY(const std::basic_string<TCHAR>& line, int& x, int& y);

    // ✅ DXGI init/capture
    bool InitDuplication();
    void UninitDuplication();
    bool CaptureDesktopBGRA(std::vector<BYTE>& outBGRA, int& outW, int& outH);

    // ✅ 스텔스(내 창 잠깐 숨김)
    void BeginStealthCapture();
    void EndStealthCapture();
};
