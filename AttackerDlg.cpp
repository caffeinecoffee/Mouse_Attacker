#include "pch.h"
#include "framework.h"
#include "Attacker.h"
#include "AttackerDlg.h"
#include "afxdialogex.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

#include <algorithm>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

static HHOOK g_hMouseHook = nullptr;
static CAttackerDlg* g_pMainDlg = nullptr;

// -------------------------------
// LowLevel Mouse Hook
// -------------------------------
LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode == HC_ACTION)
    {
        PMSLLHOOKSTRUCT p = (PMSLLHOOKSTRUCT)lParam;

        if (wParam == WM_MOUSEMOVE)
        {
            if (g_pMainDlg) g_pMainDlg->PostAddPoint(p->pt.x, p->pt.y, false);
        }
        else if (wParam == WM_LBUTTONDOWN)
        {
            if (g_pMainDlg) g_pMainDlg->PostAddPoint(p->pt.x, p->pt.y, true);
        }
    }
    return CallNextHookEx(g_hMouseHook, nCode, wParam, lParam);
}

BEGIN_MESSAGE_MAP(CAttackerDlg, CDialogEx)
    ON_WM_PAINT()
    ON_WM_QUERYDRAGICON()
    ON_WM_ERASEBKGND()
    ON_WM_DESTROY()

    ON_CBN_SELCHANGE(IDC_COMBO_ACTION, &CAttackerDlg::OnCbnSelchangeComboAction)
    ON_BN_CLICKED(IDC_BUTTON_RESET, &CAttackerDlg::OnBnClickedButtonReset)
    ON_BN_CLICKED(IDC_BUTTON_SAVE, &CAttackerDlg::OnBnClickedButtonSave)

    ON_MESSAGE(WM_APP_ADDPOINT, &CAttackerDlg::OnAddPointMsg)
END_MESSAGE_MAP()

CAttackerDlg::CAttackerDlg(CWnd* pParent)
    : CDialogEx(IDD_ATTACKERAPP_DIALOG, pParent)
    , m_smoothX(0.0), m_smoothY(0.0), m_hasSmooth(false)
    , m_lastAddTick(0), m_lastRawX(0), m_lastRawY(0), m_hasLastRaw(false)
    , m_running(false), m_captureInterval(100), m_pThread(nullptr)
    , m_pPipeThread(nullptr), m_pipeStop(0)
    , m_lastFileTime(0), m_clickCounter(0)
    , m_initingUI(true)
    , m_stealthCapture(false)      // ✅ 여기서 ON/OFF
    , m_prevAlpha(255), m_prevExStyle(0)
{
    m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
    m_outputFile.open("mouse_data_log.txt", std::ios::out);
    InitializeCriticalSection(&m_csData);
}

void CAttackerDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_COMBO_ACTION, m_comboAction);
    DDX_Control(pDX, IDC_PIC_MOUSE, m_picDesktop);
    DDX_Control(pDX, IDC_LIST_LOG, m_listLog);
    DDX_Control(pDX, IDC_BUTTON_RESET, m_btnReset);
    DDX_Control(pDX, IDC_BUTTON_SAVE, m_btnSave);
}

bool CAttackerDlg::MaskSelfWindowFromFrame(std::vector<BYTE>& bgra, int w, int h)
{
    if (bgra.empty() || w <= 0 || h <= 0) return false;

    // ✅ 이전 프레임이 없거나 크기가 다르면: 일단 저장만 하고 이번 프레임은 표시하지 않음
    if (m_prevFrameBGRA.empty() || m_prevW != w || m_prevH != h)
    {
        m_prevFrameBGRA = bgra;
        m_prevW = w; m_prevH = h;
        return false; // 이번 프레임은 RenderFrame에서 그리지 않게
    }

    RECT rcWnd{};
    if (!::GetWindowRect(GetSafeHwnd(), &rcWnd))
        return true; // 표시 가능(마스킹 못했어도 검정은 안 만들기)

    int left = max(0, rcWnd.left);
    int top = max(0, rcWnd.top);
    int right = min(w, rcWnd.right);
    int bottom = min(h, rcWnd.bottom);

    if (left < right && top < bottom)
    {
        for (int y = top; y < bottom; ++y)
        {
            BYTE* row = bgra.data() + (size_t)y * w * 4;
            BYTE* prevRow = m_prevFrameBGRA.data() + (size_t)y * w * 4;

            memcpy(row + (size_t)left * 4,
                prevRow + (size_t)left * 4,
                (size_t)(right - left) * 4);
        }
    }

    // 다음 프레임용 저장
    m_prevFrameBGRA = bgra;
    return true;
}



BOOL CAttackerDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    SetIcon(m_hIcon, TRUE);
    SetIcon(m_hIcon, FALSE);

    m_initingUI = true;

    // ✅ “검정으로 녹화되는” WDA_EXCLUDEFROMCAPTURE는 쓰지 않음
    // SetWindowDisplayAffinity(GetSafeHwnd(), WDA_NONE);

    // Combo
    m_comboAction.ResetContent();
    m_comboAction.AddString(_T("Stop"));
    m_comboAction.AddString(_T("Start (50 ms)"));
    m_comboAction.AddString(_T("Start (100 ms)"));
    m_comboAction.AddString(_T("Start (250 ms)"));
    m_comboAction.AddString(_T("Start (500 ms)"));
    m_comboAction.SetCurSel(0);

    // ListCtrl
    m_listLog.SetExtendedStyle(m_listLog.GetExtendedStyle() | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    m_listLog.InsertColumn(0, _T("X"), LVCFMT_LEFT, 60);
    m_listLog.InsertColumn(1, _T("Y"), LVCFMT_LEFT, 60);
    m_listLog.InsertColumn(2, _T("Time"), LVCFMT_LEFT, 110);
    m_listLog.InsertColumn(3, _T("ms"), LVCFMT_LEFT, 60);

    // 훅은 Start에서만
    UninstallHook();

    // Pipe thread start (연결은 받아도 Stop이면 UI 반영 안 함)
    InterlockedExchange(&m_pipeStop, 0);
    m_pPipeThread = AfxBeginThread(PipeThread, this);

    // DXGI 준비 (Start 누르기 전에도 초기화만 해둬도 됨)
    InitDuplication();

    // ✅ 시작 시 절대 캡쳐 시작하지 않게 강제 Stop
    StopCapture();

    m_initingUI = false;
    return TRUE;
}

void CAttackerDlg::OnDestroy()
{
    StopCapture();

    InterlockedExchange(&m_pipeStop, 1);

    UninitDuplication();

    if (m_outputFile.is_open())
        m_outputFile.close();

    DeleteCriticalSection(&m_csData);

    CDialogEx::OnDestroy();
}

BOOL CAttackerDlg::OnEraseBkgnd(CDC* /*pDC*/)
{
    return TRUE;
}

void CAttackerDlg::OnPaint()
{
    CPaintDC dc(this);
    if (IsIconic())
    {
        SendMessage(WM_ICONERASEBKGND, reinterpret_cast<WPARAM>(dc.GetSafeHdc()), 0);
        int cxIcon = GetSystemMetrics(SM_CXICON);
        int cyIcon = GetSystemMetrics(SM_CYICON);
        CRect rect; GetClientRect(&rect);
        int x = (rect.Width() - cxIcon + 1) / 2;
        int y = (rect.Height() - cyIcon + 1) / 2;
        dc.DrawIcon(x, y, m_hIcon);
        return;
    }
    CRect rcClient;
    GetClientRect(&rcClient);
    dc.FillSolidRect(rcClient, RGB(240, 240, 240));
}

HCURSOR CAttackerDlg::OnQueryDragIcon()
{
    return static_cast<HCURSOR>(m_hIcon);
}

// -------------------------------
// Worker -> UI
// -------------------------------
void CAttackerDlg::PostAddPoint(int x, int y, bool bClick)
{
    if (!GetSafeHwnd()) return;

    PointMsg* msg = new PointMsg;
    msg->x = x;
    msg->y = y;
    msg->isClick = bClick ? TRUE : FALSE;

    ::PostMessage(GetSafeHwnd(), WM_APP_ADDPOINT, 0, (LPARAM)msg);
}

LRESULT CAttackerDlg::OnAddPointMsg(WPARAM, LPARAM lParam)
{
    PointMsg* msg = (PointMsg*)lParam;
    if (!msg) return 0;

    // ✅ Start 안눌렀거나 Stop이면 입력/로그 누적 금지
    if (!m_running)
    {
        delete msg;
        return 0;
    }

    AddPointData_UI(msg->x, msg->y, msg->isClick ? true : false);

    delete msg;
    return 0;
}

// -------------------------------
// PipeThread
// -------------------------------
UINT CAttackerDlg::PipeThread(LPVOID pParam)
{
    CAttackerDlg* pDlg = (CAttackerDlg*)pParam;

    while (InterlockedCompareExchange(&pDlg->m_pipeStop, 0, 0) == 0)
    {
        HANDLE hPipe = CreateNamedPipe(
            _T("\\\\.\\pipe\\GANPipe"),
            PIPE_ACCESS_INBOUND,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1, 4096, 4096, 0, NULL
        );

        if (hPipe == INVALID_HANDLE_VALUE)
            break;

        BOOL connected = ConnectNamedPipe(hPipe, NULL);
        if (!connected)
        {
            DWORD err = GetLastError();
            if (err != ERROR_PIPE_CONNECTED)
            {
                CloseHandle(hPipe);
                continue;
            }
        }

        std::basic_string<TCHAR> acc;
        TCHAR buffer[256] = { 0 };
        DWORD bytesRead = 0;

        while (InterlockedCompareExchange(&pDlg->m_pipeStop, 0, 0) == 0)
        {
            BOOL ok = ReadFile(hPipe, buffer, sizeof(buffer) - sizeof(TCHAR), &bytesRead, NULL);
            if (!ok || bytesRead == 0) break;

            buffer[bytesRead / sizeof(TCHAR)] = 0;
            acc.append(buffer);

            size_t pos;
            while ((pos = acc.find(_T('\n'))) != std::basic_string<TCHAR>::npos)
            {
                std::basic_string<TCHAR> line = acc.substr(0, pos);
                acc.erase(0, pos + 1);

                int x = 0, y = 0;
                if (ParseLineToXY(line, x, y))
                {
                    // ✅ Stop이면 OnAddPointMsg에서 버림
                    pDlg->PostAddPoint(x, y, true);
                }
            }
        }

        CloseHandle(hPipe);
    }

    return 0;
}

bool CAttackerDlg::ParseLineToXY(const std::basic_string<TCHAR>& line, int& x, int& y)
{
    CString s(line.c_str());
    s.Trim();

    int tx = 0, ty = 0;
    if (_stscanf_s(s, _T("%d,%d"), &tx, &ty) == 2)
    {
        x = tx; y = ty;
        return true;
    }
    return false;
}

// -------------------------------
// Start / Stop
// -------------------------------
void CAttackerDlg::StartCapture()
{
    // ✅ 중복 시작 절대 금지
    if (m_running || m_pThread) return;

    // DXGI 준비 안 됐으면 재시도
    if (!m_duplication) InitDuplication();

    m_running = true;

    InstallHook(); // Start에서만

    m_pThread = AfxBeginThread(CaptureThread, this);
}

void CAttackerDlg::StopCapture()
{
    m_running = false;

    if (m_pThread)
    {
        WaitForSingleObject(m_pThread->m_hThread, INFINITE);
        m_pThread = nullptr;
    }

    UninstallHook(); // Stop에서 반드시 해제
}

void CAttackerDlg::InstallHook()
{
    if (!g_hMouseHook)
    {
        g_hMouseHook = SetWindowsHookEx(WH_MOUSE_LL, MouseProc, AfxGetInstanceHandle(), 0);
        if (g_hMouseHook)
            g_pMainDlg = this;
    }
}

void CAttackerDlg::UninstallHook()
{
    if (g_hMouseHook)
    {
        UnhookWindowsHookEx(g_hMouseHook);
        g_hMouseHook = nullptr;
        g_pMainDlg = nullptr;
    }
}

// -------------------------------
// CaptureThread (DXGI)
// -------------------------------
UINT CAttackerDlg::CaptureThread(LPVOID pParam)
{
    CAttackerDlg* pDlg = (CAttackerDlg*)pParam;

    while (pDlg->m_running)
    {
        pDlg->RenderFrame();
        Sleep(pDlg->m_captureInterval);
    }
    return 0;
}

// -------------------------------
// ✅ 스텔스 캡쳐: 캡쳐 직전 잠깐 내 창 숨김(Alpha=0)
// -------------------------------
void CAttackerDlg::BeginStealthCapture()
{
    if (!m_stealthCapture) return;

    HWND h = GetSafeHwnd();
    if (!IsWindow(h)) return;

    m_prevExStyle = GetWindowLong(h, GWL_EXSTYLE);

    // WS_EX_LAYERED 부여
    if (!(m_prevExStyle & WS_EX_LAYERED))
        SetWindowLong(h, GWL_EXSTYLE, m_prevExStyle | WS_EX_LAYERED);

    // 현재 alpha 저장(대충 255로 가정해도 되지만 안전하게)
    m_prevAlpha = 255;
    BYTE alpha = 0;
    ::SetLayeredWindowAttributes(h, 0, alpha, LWA_ALPHA);

    // DWM 동기화(투명 상태 반영)
    DwmFlush();
}

void CAttackerDlg::EndStealthCapture()
{
    if (!m_stealthCapture) return;

    HWND h = GetSafeHwnd();
    if (!IsWindow(h)) return;

    ::SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);

    // 원래 layered가 아니었으면 원복
    if (!(m_prevExStyle & WS_EX_LAYERED))
        SetWindowLong(h, GWL_EXSTYLE, m_prevExStyle);

    DwmFlush();
}

// -------------------------------
// DXGI init/uninit
// -------------------------------
bool CAttackerDlg::InitDuplication()
{
    UninitDuplication();

    HRESULT hr = S_OK;

    D3D_FEATURE_LEVEL fl;
    hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION,
        &m_d3dDevice, &fl, &m_d3dContext
    );
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    hr = m_d3dDevice.As(&dxgiDevice);
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetAdapter(&adapter);
    if (FAILED(hr)) return false;

    // 0번 출력(주 모니터). 멀티모니터면 여기 선택 로직 추가 가능
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    hr = adapter->EnumOutputs(0, &output);
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IDXGIOutput1> output1;
    hr = output.As(&output1);
    if (FAILED(hr)) return false;

    hr = output1->DuplicateOutput(m_d3dDevice.Get(), &m_duplication);
    if (FAILED(hr)) return false;

    m_duplication->GetDesc(&m_duplDesc);
    return true;
}

void CAttackerDlg::UninitDuplication()
{
    m_stagingTex.Reset();
    m_duplication.Reset();
    m_d3dContext.Reset();
    m_d3dDevice.Reset();
}

bool CAttackerDlg::CaptureDesktopBGRA(std::vector<BYTE>& outBGRA, int& outW, int& outH)
{
    if (!m_duplication) return false;

    DXGI_OUTDUPL_FRAME_INFO fi{};
    Microsoft::WRL::ComPtr<IDXGIResource> res;

    // 캡쳐 전에 내 창을 “잠깐 숨김” → 프레임에 내 창이 안 들어가서 거울 제거
    //BeginStealthCapture();
    //HRESULT hr = m_duplication->AcquireNextFrame(16, &fi, &res);
    //EndStealthCapture();

    HRESULT hr = m_duplication->AcquireNextFrame(16, &fi, &res);

    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return false;

    if (hr == DXGI_ERROR_ACCESS_LOST)
    {
        InitDuplication();
        return false;
    }
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    hr = res.As(&tex);
    if (FAILED(hr))
    {
        m_duplication->ReleaseFrame();
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);

    outW = (int)desc.Width;
    outH = (int)desc.Height;

    // staging texture 준비(한번만 생성/사이즈 바뀌면 재생성)
    if (!m_stagingTex)
    {
        D3D11_TEXTURE2D_DESC sd = desc;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.MiscFlags = 0;

        hr = m_d3dDevice->CreateTexture2D(&sd, nullptr, &m_stagingTex);
        if (FAILED(hr))
        {
            m_duplication->ReleaseFrame();
            return false;
        }
    }

    m_d3dContext->CopyResource(m_stagingTex.Get(), tex.Get());

    D3D11_MAPPED_SUBRESOURCE map{};
    hr = m_d3dContext->Map(m_stagingTex.Get(), 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr))
    {
        m_duplication->ReleaseFrame();
        return false;
    }

    // BGRA(4바이트)
    outBGRA.resize((size_t)outW * outH * 4);

    BYTE* dst = outBGRA.data();
    BYTE* src = (BYTE*)map.pData;

    // row-by-row copy (map.RowPitch 고려)
    for (int y = 0; y < outH; ++y)
    {
        memcpy(dst + (size_t)y * outW * 4, src + (size_t)y * map.RowPitch, (size_t)outW * 4);
    }

    m_d3dContext->Unmap(m_stagingTex.Get(), 0);
    m_duplication->ReleaseFrame();
    return true;
}

// -------------------------------
// RenderFrame: DXGI 프레임을 PictureControl에 출력 + 오버레이
// -------------------------------
void CAttackerDlg::RenderFrame()
{
    HWND hPic = m_picDesktop.GetSafeHwnd();
    if (!hPic) return;

    CRect rcPic;
    ::GetClientRect(hPic, &rcPic);
    int picW = rcPic.Width();
    int picH = rcPic.Height();
    if (picW <= 0 || picH <= 0) return;

    std::vector<BYTE> bgra;
    int capW = 0, capH = 0;
    if (!CaptureDesktopBGRA(bgra, capW, capH))
        return;

    HDC hdcPic = ::GetDC(hPic);
    if (!hdcPic) return;

    // 메모리 DC
    HDC hdcMem = CreateCompatibleDC(hdcPic);
    HBITMAP hbm = CreateCompatibleBitmap(hdcPic, picW, picH);
    HGDIOBJ old = SelectObject(hdcMem, hbm);

    // DIB 그리기
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = capW;
    bmi.bmiHeader.biHeight = -capH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    if (!CaptureDesktopBGRA(bgra, capW, capH))
        return;

    // ✅ 내 창 영역 마스킹(거울 제거, 깜빡임 없음)
    MaskSelfWindowFromFrame(bgra, capW, capH);

    SetStretchBltMode(hdcMem, HALFTONE);
    StretchDIBits(
        hdcMem,
        0, 0, picW, picH,
        0, 0, capW, capH,
        bgra.data(),
        &bmi,
        DIB_RGB_COLORS,
        SRCCOPY
    );

    // snapshot + overlay
    std::vector<MouseData> snapshot;
    EnterCriticalSection(&m_csData);
    snapshot = m_mouseData;
    LeaveCriticalSection(&m_csData);

    CDC dcMem;
    dcMem.Attach(hdcMem);
    DrawMousePath(&dcMem, picW, picH, snapshot);
    dcMem.Detach();

    BitBlt(hdcPic, 0, 0, picW, picH, hdcMem, 0, 0, SRCCOPY);

    SelectObject(hdcMem, old);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ::ReleaseDC(hPic, hdcPic);

}

// -------------------------------
// AddPointData_UI (네가 쓰던 스무딩 유지)
// -------------------------------
void CAttackerDlg::AddPointData_UI(int x, int y, bool bClick)
{
    // 클릭은 즉시 반영
    if (bClick)
    {
        m_hasSmooth = true;
        m_smoothX = (double)x;
        m_smoothY = (double)y;
    }
    else
    {
        DWORD nowTick = GetTickCount();
        if (m_lastAddTick != 0 && (nowTick - m_lastAddTick) < 4) return;

        if (m_hasLastRaw)
        {
            int dx = x - m_lastRawX;
            int dy = y - m_lastRawY;
            if (dx * dx + dy * dy < 3 * 3) return;
        }

        m_lastRawX = x; m_lastRawY = y; m_hasLastRaw = true;
        m_lastAddTick = nowTick;

        const double alpha = 0.70;
        if (!m_hasSmooth) { m_smoothX = x; m_smoothY = y; m_hasSmooth = true; }
        else {
            m_smoothX = alpha * x + (1.0 - alpha) * m_smoothX;
            m_smoothY = alpha * y + (1.0 - alpha) * m_smoothY;
        }
        x = (int)std::lround(m_smoothX);
        y = (int)std::lround(m_smoothY);
    }

    SYSTEMTIME st;
    GetLocalTime(&st);

    FILETIME ft;
    SystemTimeToFileTime(&st, &ft);
    ULONGLONG currentFT = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;

    DWORD diff = 0;
    if (m_lastFileTime != 0)
        diff = (DWORD)((currentFT - m_lastFileTime) / 10000ULL);
    m_lastFileTime = currentFT;

    CString timeStr;
    timeStr.Format(_T("%02d:%02d:%02d.%03d"),
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    MouseData md{};
    md.x = x;
    md.y = y;
    md.isClick = bClick;
    md.diffMs = diff;
    md.timeStr = timeStr;
    md.clickIndex = bClick ? ++m_clickCounter : 0;

    EnterCriticalSection(&m_csData);
    m_mouseData.push_back(md);
    LeaveCriticalSection(&m_csData);

    InsertLogItem(x, y, diff, timeStr, bClick);
    AppendFileLog(md);
}

void CAttackerDlg::AppendFileLog(const MouseData& md)
{
    if (!m_outputFile.is_open()) return;

    m_outputFile
        << md.x << "\t"
        << md.y << "\t"
        << (LPCTSTR)md.timeStr << "\t"
        << md.diffMs << "\t"
        << (md.isClick ? "CLICK" : "MOVE")
        << "\n";
}

// -------------------------------
// DrawMousePath (너 기존 그대로)
// -------------------------------
void CAttackerDlg::DrawMousePath(CDC* pDC, int destW, int destH, const std::vector<MouseData>& dataSnapshot)
{
    if (dataSnapshot.empty()) return;

    int maxX = GetSystemMetrics(SM_CXSCREEN);
    int maxY = GetSystemMetrics(SM_CYSCREEN);
    int w = maxX; if (w <= 0) w = 1;
    int h = maxY; if (h <= 0) h = 1;

    float scaleX = (float)destW / w;
    float scaleY = (float)destH / h;
    float scale = min(scaleX, scaleY);

    CPen penLine(PS_SOLID, 2, RGB(0, 0, 0));
    CPen penCircle(PS_SOLID, 1, RGB(255, 0, 0));
    CBrush brushCircle(RGB(255, 0, 0));

    auto transform = [&](int x, int y) {
        float tx = x * scale;
        float ty = y * scale;
        return CPoint((int)tx, (int)ty);
        };

    for (size_t i = 0; i < dataSnapshot.size(); i++)
    {
        CPoint curPt = transform(dataSnapshot[i].x, dataSnapshot[i].y);

        if (i > 0)
        {
            CPoint prevPt = transform(dataSnapshot[i - 1].x, dataSnapshot[i - 1].y);
            CPen* pOldPen = pDC->SelectObject(&penLine);
            pDC->MoveTo(prevPt);
            pDC->LineTo(curPt);
            pDC->SelectObject(pOldPen);
        }

        if (dataSnapshot[i].isClick)
        {
            CPen* pOldPen = pDC->SelectObject(&penCircle);
            CBrush* pOldBr = pDC->SelectObject(&brushCircle);

            int r = 4;
            pDC->Ellipse(curPt.x - r, curPt.y - r, curPt.x + r, curPt.y + r);

            pDC->SelectObject(pOldBr);
            pDC->SelectObject(pOldPen);

            CString label;
            label.Format(_T("%d"), dataSnapshot[i].clickIndex);

            COLORREF oldColor = pDC->SetTextColor(RGB(255, 255, 255));
            int oldBkMode = pDC->SetBkMode(TRANSPARENT);

            pDC->TextOut(curPt.x + 6, curPt.y - 6, label);

            pDC->SetTextColor(oldColor);
            pDC->SetBkMode(oldBkMode);
        }
    }
}

void CAttackerDlg::InsertLogItem(int x, int y, unsigned diff, CString timeStr, bool /*bClick*/)
{
    int rowCount = m_listLog.GetItemCount();

    CString sx; sx.Format(_T("%d"), x);
    int row = m_listLog.InsertItem(rowCount, sx);

    CString sy; sy.Format(_T("%d"), y);
    m_listLog.SetItemText(row, 1, sy);

    m_listLog.SetItemText(row, 2, timeStr);

    CString sdiff; sdiff.Format(_T("%u"), diff);
    m_listLog.SetItemText(row, 3, sdiff);
}

void CAttackerDlg::ClearPictureControl()
{
    HWND hPic = m_picDesktop.GetSafeHwnd();
    if (!hPic) return;

    HDC hdc = ::GetDC(hPic);
    if (!hdc) return;

    CRect rc;
    ::GetClientRect(hPic, &rc);

    // 흰색으로 채우기
    HBRUSH hBrush = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &rc, hBrush);
    DeleteObject(hBrush);

    ::ReleaseDC(hPic, hdc);
}

void CAttackerDlg::OnBnClickedButtonReset()
{
    // 1) 리스트 초기화
    m_listLog.DeleteAllItems();

    // 2) 데이터 초기화
    EnterCriticalSection(&m_csData);
    m_mouseData.clear();
    LeaveCriticalSection(&m_csData);

    m_clickCounter = 0;
    m_lastFileTime = 0;

    m_hasSmooth = false;
    m_hasLastRaw = false;
    m_lastAddTick = 0;

    // ✅ 3) 화면(픽처컨트롤)도 즉시 지우기
    ClearPictureControl();

    // ✅ 4) 거울 제거용 prev frame도 초기화 (다음 프레임부터 정상)
    m_prevFrameBGRA.clear();
    m_prevW = 0;
    m_prevH = 0;
}


void CAttackerDlg::OnBnClickedButtonSave()
{
    CStdioFile file;
    if (file.Open(_T("mouse_log_saved.csv"),
        CFile::modeCreate | CFile::modeWrite | CFile::typeText))
    {
        file.WriteString(_T("X,Y,Time,ms\n"));

        std::vector<MouseData> snapshot;
        EnterCriticalSection(&m_csData);
        snapshot = m_mouseData;
        LeaveCriticalSection(&m_csData);

        for (const auto& md : snapshot)
        {
            CString line;
            CString fakeTimeStr = _T("=") + CString("\"") + md.timeStr + CString("\"");
            line.Format(_T("%d,%d,%s,%u\n"), md.x, md.y, (LPCTSTR)fakeTimeStr, md.diffMs);
            file.WriteString(line);
        }

        file.Close();
        AfxMessageBox(_T("CSV 파일로 저장되었습니다."));
    }
    else
    {
        AfxMessageBox(_T("CSV 파일 열기 실패"));
    }
}

void CAttackerDlg::OnCbnSelchangeComboAction()
{
    if (m_initingUI) return; // ✅ 시작할 때 자동 실행 방지

    int sel = m_comboAction.GetCurSel();

    switch (sel)
    {
    case 0:
        StopCapture();
        return;
    case 1: m_captureInterval = 50; break;
    case 2: m_captureInterval = 100; break;
    case 3: m_captureInterval = 250; break;
    case 4: m_captureInterval = 500; break;
    }
    StartCapture();
}
