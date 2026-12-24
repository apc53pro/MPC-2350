// platform_pc.c - platform.tch on Windows for the game player: Win32 window,
// keyboard, mouse, time, files and presentation. Drawing is pc_render.c
// (OpenGL 3.3) and audio pc_audio.c (WinMM). Nothing here emulates the RP2350
// or the Nano GPU; each call follows the firmware service's documented
// behavior (return values, error codes, one audio voice).
//
// Command line (for tests and the editor):
//   --data DIR           the game's data folder (default: data\ beside the exe)
//   --capture file.bmp   save frame N (see --frames) as a BMP and quit
//   --frames N           quit after N frames (default with --capture: 60)
//   --fixed-step         time advances exactly 16 ms per frame; fixed random seed
//   --hold KEY:FROM:TO   hold HID key KEY (hex) during frames FROM..TO
//   --mouse X:Y:BUTTONS:FROM:TO  put the mouse at (X, Y) in screen pixels with
//                        BUTTONS (hex PF_MOUSE_* bits) held during frames FROM..TO
//   --scale N            window scale (default 2)
//   --title TEXT         window title

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <GL/gl.h>
#include <direct.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "platform.tch"
#include "pc_render.h"

#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x0001
typedef HGLRC (WINAPI *PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int *);
typedef BOOL (WINAPI *PFN_wglSwapIntervalEXT)(int);

// pc_audio.c
void pca_shutdown(void);

static HWND pcWindow;
static HDC pcDc;
static HGLRC pcGl;
static int pcQuit;
static int pcFocused = 1;
static LARGE_INTEGER pcFrequency, pcStart;
static unsigned pcFrames, pcFpsFrames, pcFpsValue, pcFpsStart;
static char pcTitle[128] = "MPC3D player";
static char pcDataDir[MAX_PATH];

// Keyboard: held state, and edges/characters collected during one pf_poll.
static unsigned char pcKeys[256], pcPressed[256], pcReleased[256];
#define PC_CHAR_QUEUE 32
static unsigned pcChars[PC_CHAR_QUEUE];
static int pcCharCount, pcCharNext;

// Mouse, in 640x480 screen pixels.
static RECT pcView;                       // Where the frame is shown in the window
static int pcMouseX, pcMouseY;            // Last position
static unsigned pcButtons, pcMousePressed, pcMouseReleased;
static int pcWheel, pcMoveX, pcMoveY;     // Accumulated since the previous frame
static int pcLastClientX = -1, pcLastClientY = -1;
static int pcRelative, pcCursorHidden, pcCursorWanted = 1;
static struct PfMouse pcMouseFrame;

// Random: xorshift32.
static unsigned pcRandom = 0x2545f491u;

// Test and editor options.
static int pcScale = 2;
static int pcFixedStep;
static unsigned pcVirtualMs;
static int pcMaxFrames = -1;
static const char *pcCapturePath;
#define PC_MAX_HOLDS 16
static unsigned pcHoldKey[PC_MAX_HOLDS];
static int pcHoldFrom[PC_MAX_HOLDS], pcHoldTo[PC_MAX_HOLDS], pcHoldCount;
static int pcMouseInject, pcInjectX, pcInjectY, pcInjectFrom, pcInjectTo;
static unsigned pcInjectButtons;

// ---- Keyboard ---------------------------------------------------------------

static unsigned pc_hid_from_vk(WPARAM vk, LPARAM lp) {
    int extended = (lp >> 24) & 1;
    unsigned scan = (unsigned)((lp >> 16) & 0xff);
    if (vk >= 'A' && vk <= 'Z') return 0x04u + (unsigned)(vk - 'A');
    if (vk >= '1' && vk <= '9') return 0x1eu + (unsigned)(vk - '1');
    if (vk == '0') return 0x27u;
    if (vk >= VK_F1 && vk <= VK_F12) return 0x3au + (unsigned)(vk - VK_F1);
    switch (vk) {
    case VK_RETURN: return 0x28u;
    case VK_ESCAPE: return 0x29u;
    case VK_BACK: return 0x2au;
    case VK_TAB: return 0x2bu;
    case VK_SPACE: return 0x2cu;
    case VK_OEM_MINUS: return 0x2du;
    case VK_OEM_PLUS: return 0x2eu;
    case VK_OEM_4: return 0x2fu;
    case VK_OEM_6: return 0x30u;
    case VK_OEM_5: return 0x31u;
    case VK_OEM_1: return 0x33u;
    case VK_OEM_7: return 0x34u;
    case VK_OEM_3: return 0x35u;
    case VK_OEM_COMMA: return 0x36u;
    case VK_OEM_PERIOD: return 0x37u;
    case VK_OEM_2: return 0x38u;
    case VK_INSERT: return 0x49u;
    case VK_HOME: return 0x4au;
    case VK_PRIOR: return 0x4bu;
    case VK_DELETE: return 0x4cu;
    case VK_END: return 0x4du;
    case VK_NEXT: return 0x4eu;
    case VK_RIGHT: return 0x4fu;
    case VK_LEFT: return 0x50u;
    case VK_DOWN: return 0x51u;
    case VK_UP: return 0x52u;
    case VK_CONTROL: return extended ? 0xe4u : 0xe0u;
    case VK_SHIFT: return scan == 0x36u ? 0xe5u : 0xe1u;
    case VK_MENU: return extended ? 0xe6u : 0xe2u;
    }
    return 0u;
}

// ---- Mouse ------------------------------------------------------------------

static void pc_client_to_screen(int cx, int cy, int *x, int *y) {
    int w = pcView.right - pcView.left, h = pcView.bottom - pcView.top;
    if (w <= 0 || h <= 0) { *x = 0; *y = 0; return; }
    int sx = (cx - pcView.left) * PF_WIDTH / w, sy = (cy - pcView.top) * PF_HEIGHT / h;
    *x = sx < 0 ? 0 : (sx >= PF_WIDTH ? PF_WIDTH - 1 : sx);
    *y = sy < 0 ? 0 : (sy >= PF_HEIGHT ? PF_HEIGHT - 1 : sy);
}

static void pc_update_cursor(void) {
    int hide = pcRelative || !pcCursorWanted;
    if (hide && !pcCursorHidden) { ShowCursor(FALSE); pcCursorHidden = 1; }
    if (!hide && pcCursorHidden) { ShowCursor(TRUE); pcCursorHidden = 0; }
    if (pcRelative && pcFocused) {
        RECT r;
        GetClientRect(pcWindow, &r);
        MapWindowPoints(pcWindow, NULL, (POINT *)&r, 2);
        ClipCursor(&r);
    } else {
        ClipCursor(NULL);
    }
}

// Mouse movement in screen pixels from a client-coordinate change.
static void pc_add_motion(int dcx, int dcy) {
    int w = pcView.right - pcView.left, h = pcView.bottom - pcView.top;
    if (w <= 0 || h <= 0) return;
    pcMoveX += dcx * PF_WIDTH / w;
    pcMoveY += dcy * PF_HEIGHT / h;
}

static void pc_button(unsigned bit, int down) {
    if (down) {
        if (!(pcButtons & bit)) pcMousePressed |= bit;
        pcButtons |= bit;
        SetCapture(pcWindow);
    } else {
        if (pcButtons & bit) pcMouseReleased |= bit;
        pcButtons &= ~bit;
        if (!pcButtons) ReleaseCapture();
    }
}

static LRESULT CALLBACK pc_window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLOSE:
        pcQuit = 1;
        return 0;
    case WM_SETFOCUS:
        pcFocused = 1;
        pc_update_cursor();
        return 0;
    case WM_KILLFOCUS:
        pcFocused = 0;
        memset(pcKeys, 0, sizeof pcKeys);
        pcButtons = 0;
        ClipCursor(NULL);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        unsigned hid = pc_hid_from_vk(wp, lp);
        int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        int repeat = down && (lp & (1 << 30));
        if (hid) {
            if (down && !repeat) pcPressed[hid] = 1;
            if (!down) pcReleased[hid] = 1;
            pcKeys[hid] = (unsigned char)down;
        }
        if (wp == VK_F4 && msg == WM_SYSKEYDOWN) pcQuit = 1;
        if (msg == WM_KEYDOWN) break;   // TranslateMessage makes WM_CHAR
        return 0;
    }
    case WM_CHAR:
        if (wp >= 32 && wp < 127 && pcCharCount < PC_CHAR_QUEUE) pcChars[pcCharCount++] = (unsigned)wp;
        else if ((wp == 8 || wp == 13) && pcCharCount < PC_CHAR_QUEUE) pcChars[pcCharCount++] = (unsigned)wp;
        return 0;
    case WM_MOUSEMOVE: {
        int cx = GET_X_LPARAM(lp), cy = GET_Y_LPARAM(lp);
        if (!pcRelative) {
            if (pcLastClientX >= 0) pc_add_motion(cx - pcLastClientX, cy - pcLastClientY);
            pc_client_to_screen(cx, cy, &pcMouseX, &pcMouseY);
        }
        pcLastClientX = cx; pcLastClientY = cy;
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: pc_button(PF_MOUSE_LEFT, msg == WM_LBUTTONDOWN); return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: pc_button(PF_MOUSE_RIGHT, msg == WM_RBUTTONDOWN); return 0;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: pc_button(PF_MOUSE_MIDDLE, msg == WM_MBUTTONDOWN); return 0;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP:
        pc_button(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? PF_MOUSE_BACK : PF_MOUSE_FORWARD, msg == WM_XBUTTONDOWN);
        return TRUE;
    case WM_MOUSEWHEEL:
        // Positive away from the user, as the IntelliMouse wheel.
        pcWheel += GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor((pcRelative || !pcCursorWanted) ? NULL : LoadCursor(NULL, IDC_ARROW)); return TRUE; }
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---- Setup ------------------------------------------------------------------

static void pc_parse_arguments(void) {
    for (int i = 1; i < __argc; ++i) {
        const char *a = __argv[i];
        const char *next = i + 1 < __argc ? __argv[i + 1] : 0;
        if (!strcmp(a, "--capture") && next) { pcCapturePath = next; ++i; }
        else if (!strcmp(a, "--frames") && next) { pcMaxFrames = atoi(next); ++i; }
        else if (!strcmp(a, "--fixed-step")) pcFixedStep = 1;
        else if (!strcmp(a, "--scale") && next) { pcScale = atoi(next); ++i; }
        else if (!strcmp(a, "--title") && next) { snprintf(pcTitle, sizeof pcTitle, "%s", next); ++i; }
        else if (!strcmp(a, "--data") && next) { snprintf(pcDataDir, sizeof pcDataDir, "%s", next); ++i; }
        else if (!strcmp(a, "--hold") && next && pcHoldCount < PC_MAX_HOLDS) {
            unsigned key = 0; int from = 0, to = 0;
            if (sscanf(next, "%x:%d:%d", &key, &from, &to) == 3) {
                pcHoldKey[pcHoldCount] = key & 255u;
                pcHoldFrom[pcHoldCount] = from;
                pcHoldTo[pcHoldCount] = to;
                ++pcHoldCount;
            }
            ++i;
        } else if (!strcmp(a, "--mouse") && next) {
            if (sscanf(next, "%d:%d:%x:%d:%d", &pcInjectX, &pcInjectY, &pcInjectButtons, &pcInjectFrom, &pcInjectTo) == 5)
                pcMouseInject = 1;
            ++i;
        }
    }
    if (pcScale < 1) pcScale = 1;
    if (pcCapturePath && pcMaxFrames < 0) pcMaxFrames = 60;
    if (!pcDataDir[0]) {
        char exe[MAX_PATH];
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        char *slash = strrchr(exe, '\\');
        if (slash) *slash = 0;
        snprintf(pcDataDir, sizeof pcDataDir, "%s\\data", exe);
    }
    if (pcFixedStep) pcRandom = 0x2545f491u;
    else pcRandom = (unsigned)GetTickCount() * 2654435761u | 1u;
}

int pf_init(void) {
    pc_parse_arguments();
    QueryPerformanceFrequency(&pcFrequency);
    QueryPerformanceCounter(&pcStart);

    HINSTANCE instance = GetModuleHandleA(0);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = pc_window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.lpszClassName = "MPC3DPlayer";
    RegisterClassA(&wc);
    RECT r = { 0, 0, PF_WIDTH * pcScale, PF_HEIGHT * pcScale };
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&r, style, FALSE);
    pcWindow = CreateWindowA("MPC3DPlayer", pcTitle, style, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, 0, 0, instance, 0);
    if (!pcWindow) return 0;
    pcDc = GetDC(pcWindow);
    pcView.left = 0; pcView.top = 0; pcView.right = PF_WIDTH * pcScale; pcView.bottom = PF_HEIGHT * pcScale;

    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int format = ChoosePixelFormat(pcDc, &pfd);
    if (!format || !SetPixelFormat(pcDc, format, &pfd)) return 0;
    HGLRC legacy = wglCreateContext(pcDc);
    if (!legacy || !wglMakeCurrent(pcDc, legacy)) return 0;
    PFN_wglCreateContextAttribsARB createAttribs =
        (PFN_wglCreateContextAttribsARB)pcr_gl_proc("wglCreateContextAttribsARB");
    pcGl = legacy;
    if (createAttribs) {
        int attributes[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                             WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0 };
        HGLRC core = createAttribs(pcDc, 0, attributes);
        if (core) {
            wglMakeCurrent(0, 0);
            wglDeleteContext(legacy);
            wglMakeCurrent(pcDc, core);
            pcGl = core;
        }
    }
    PFN_wglSwapIntervalEXT swapInterval = (PFN_wglSwapIntervalEXT)pcr_gl_proc("wglSwapIntervalEXT");
    if (swapInterval) swapInterval(pcCapturePath ? 0 : 1);   // 60 Hz like the device
    if (!pcr_init()) return 0;
    if (!pcCapturePath) {
        ShowWindow(pcWindow, SW_SHOW);
        SetForegroundWindow(pcWindow);
    }
    atexit(pca_shutdown);
    return 1;
}

// ---- Time, input --------------------------------------------------------------

static int pc_injecting(void) {
    return pcMouseInject && (int)pcFrames >= pcInjectFrom && (int)pcFrames <= pcInjectTo;
}

int pf_poll(void) {
    memset(pcPressed, 0, sizeof pcPressed);
    memset(pcReleased, 0, sizeof pcReleased);
    pcCharCount = 0;
    pcCharNext = 0;
    pcMousePressed = 0;
    pcMouseReleased = 0;
    pcWheel = 0;
    pcMoveX = 0;
    pcMoveY = 0;
    MSG msg;
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    // Relative mode: measure from the window center and put the cursor back.
    if (pcRelative && pcFocused) {
        RECT r;
        GetClientRect(pcWindow, &r);
        POINT center = { (r.right - r.left) / 2, (r.bottom - r.top) / 2 }, now;
        GetCursorPos(&now);
        ScreenToClient(pcWindow, &now);
        pc_add_motion(now.x - center.x, now.y - center.y);
        ClientToScreen(pcWindow, &center);
        SetCursorPos(center.x, center.y);
    }
    pcMouseFrame.x = pcMouseX;
    pcMouseFrame.y = pcMouseY;
    pcMouseFrame.buttons = pcButtons;
    pcMouseFrame.pressed = pcMousePressed;
    pcMouseFrame.released = pcMouseReleased;
    pcMouseFrame.dx = pcMoveX;
    pcMouseFrame.dy = pcMoveY;
    pcMouseFrame.wheel = pcWheel;
    pcMouseFrame.connected = 1;
    if (pcMouseInject) {
        static unsigned previous;
        unsigned now = pc_injecting() ? pcInjectButtons : 0u;
        if (pc_injecting()) { pcMouseFrame.x = pcInjectX; pcMouseFrame.y = pcInjectY; }
        pcMouseFrame.buttons |= now;
        pcMouseFrame.pressed |= now & ~previous;
        pcMouseFrame.released |= previous & ~now;
        previous = now;
    }
    if (pcFixedStep) pcVirtualMs += 16u;
    if (pcMaxFrames >= 0 && (int)pcFrames >= pcMaxFrames) pcQuit = 1;
    return pcQuit ? PF_QUIT : PF_RUN;
}

unsigned pf_millis(void) {
    if (pcFixedStep) return pcVirtualMs;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (unsigned)((now.QuadPart - pcStart.QuadPart) * 1000 / pcFrequency.QuadPart);
}

unsigned pf_micros(void) {
    if (pcFixedStep) return pcVirtualMs * 1000u;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (unsigned)((now.QuadPart - pcStart.QuadPart) * 1000000 / pcFrequency.QuadPart);
}

unsigned pf_random(void) {
    unsigned x = pcRandom;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    pcRandom = x;
    return x;
}

static int pc_held(unsigned key, int frame) {
    for (int i = 0; i < pcHoldCount; ++i)
        if (pcHoldKey[i] == key && frame >= pcHoldFrom[i] && frame <= pcHoldTo[i]) return 1;
    return 0;
}

int pf_key_down(unsigned key) {
    if (key > 255u) return 0;
    return pc_held(key, (int)pcFrames) || (pcFocused && pcKeys[key]);
}

int pf_key_pressed(unsigned key) {
    if (key > 255u) return 0;
    return pcPressed[key] || (pc_held(key, (int)pcFrames) && !pc_held(key, (int)pcFrames - 1));
}

int pf_key_released(unsigned key) {
    if (key > 255u) return 0;
    return pcReleased[key] || (!pc_held(key, (int)pcFrames) && pc_held(key, (int)pcFrames - 1));
}

unsigned pf_next_char(void) {
    if (pcCharNext >= pcCharCount) return 0u;
    return pcChars[pcCharNext++];
}

int pf_mouse(struct PfMouse *m) {
    *m = pcMouseFrame;
    return m->connected;
}

void pf_mouse_relative(int enabled) {
    pcRelative = enabled != 0;
    pc_update_cursor();
    if (pcRelative && pcFocused) {
        RECT r;
        GetClientRect(pcWindow, &r);
        POINT center = { (r.right - r.left) / 2, (r.bottom - r.top) / 2 };
        ClientToScreen(pcWindow, &center);
        SetCursorPos(center.x, center.y);
    }
}

void pf_mouse_cursor(int visible) {
    pcCursorWanted = visible != 0;
    pc_update_cursor();
}

float pf_sin(float x) { return sinf(x); }
float pf_cos(float x) { return cosf(x); }
float pf_sqrt(float x) { return sqrtf(x); }

// ---- Files: the data folder stands in for the program's SD folder ---------------

// The Windows path of a data-folder name, or 0 for names the device refuses too
// (empty, absolute, containing "..", longer than 255 bytes with the folder).
int pc_resolve(const char *name, char *out, int capacity) {
    if (!name || !name[0] || name[0] == '/' || name[0] == '\\' || strstr(name, "..") || strchr(name, ':')) return 0;
    if (strlen(name) > PF_PATH_MAX) return 0;
    int n = snprintf(out, (size_t)capacity, "%s\\%s", pcDataDir, name);
    if (n < 0 || n >= capacity) return 0;
    for (char *p = out; *p; ++p) if (*p == '/') *p = '\\';
    return 1;
}

int pf_file_exists(const char *name) {
    char path[MAX_PATH];
    return pc_resolve(name, path, sizeof path) && GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

int pf_file_size(const char *name) {
    char path[MAX_PATH];
    if (!pc_resolve(name, path, sizeof path)) return PF_FILE_BAD_ARGUMENT;
    struct _stat st;
    if (_stat(path, &st) != 0 || (st.st_mode & _S_IFDIR)) return PF_FILE_NOT_FOUND;
    return (int)st.st_size;
}

int pf_file_read(const char *name, void *buffer, unsigned offset, unsigned bytes) {
    char path[MAX_PATH];
    if (!pc_resolve(name, path, sizeof path) || (!buffer && bytes)) return PF_FILE_BAD_ARGUMENT;
    if (!bytes) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return PF_FILE_NOT_FOUND;
    // Like an SD card's file layer, no seeking past the end.
    fseek(f, 0, SEEK_END);
    if ((long)offset > ftell(f) || fseek(f, (long)offset, SEEK_SET) != 0) { fclose(f); return PF_FILE_SEEK_FAILED; }
    size_t got = fread(buffer, 1, bytes, f);
    int failed = ferror(f);
    fclose(f);
    return failed ? PF_FILE_IO_ERROR : (int)got;
}

int pf_file_write(const char *name, const void *buffer, unsigned offset, unsigned bytes) {
    char path[MAX_PATH];
    if (!pc_resolve(name, path, sizeof path) || (!buffer && bytes)) return PF_FILE_BAD_ARGUMENT;
    if (!bytes) return 0;
    FILE *f = fopen(path, "r+b");
    if (!f) f = fopen(path, "w+b");   // Create; never truncate an existing file
    if (!f) return PF_FILE_CANNOT_WRITE;
    // Writes may append at the end but not leave a gap: SD file layers refuse
    // to seek past the end, so the PC refuses too.
    fseek(f, 0, SEEK_END);
    if ((long)offset > ftell(f) || fseek(f, (long)offset, SEEK_SET) != 0) { fclose(f); return PF_FILE_SEEK_FAILED; }
    size_t put = fwrite(buffer, 1, bytes, f);
    int failed = ferror(f);
    fclose(f);
    return failed ? PF_FILE_IO_ERROR : (int)put;
}

int pf_file_create(const char *name) {
    char path[MAX_PATH];
    if (!pc_resolve(name, path, sizeof path)) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int pf_file_delete(const char *name) {
    char path[MAX_PATH];
    return pc_resolve(name, path, sizeof path) && DeleteFileA(path);
}

int pf_dir_make(const char *name) {
    char path[MAX_PATH];
    return pc_resolve(name, path, sizeof path) && CreateDirectoryA(path, NULL);
}

// ---- Frames -----------------------------------------------------------------

void pf_frame_begin(uint rgb) { pcr_begin(rgb); }

static void pc_capture(const char *path) {
    static unsigned char rgba[PF_WIDTH * PF_HEIGHT * 4];
    pcr_read_rgba(rgba);
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "MPC3D: cannot write %s\n", path); return; }
    unsigned rowBytes = PF_WIDTH * 3, imageBytes = rowBytes * PF_HEIGHT;
    unsigned char header[54];
    memset(header, 0, sizeof header);
    header[0] = 'B'; header[1] = 'M';
    unsigned fileBytes = 54 + imageBytes;
    memcpy(header + 2, &fileBytes, 4);
    unsigned offset = 54, infoBytes = 40, width = PF_WIDTH, height = PF_HEIGHT;
    memcpy(header + 10, &offset, 4);
    memcpy(header + 14, &infoBytes, 4);
    memcpy(header + 18, &width, 4);
    memcpy(header + 22, &height, 4);
    header[26] = 1; header[28] = 24;
    memcpy(header + 34, &imageBytes, 4);
    fwrite(header, 1, sizeof header, f);
    // OpenGL rows run bottom-up, as BMP rows do.
    static unsigned char row[PF_WIDTH * 3];
    for (int y = 0; y < PF_HEIGHT; ++y) {
        for (int x = 0; x < PF_WIDTH; ++x) {
            const unsigned char *p = &rgba[(y * PF_WIDTH + x) * 4];
            row[x * 3] = p[2]; row[x * 3 + 1] = p[1]; row[x * 3 + 2] = p[0];
        }
        fwrite(row, 1, rowBytes, f);
    }
    fclose(f);
    printf("MPC3D: captured frame %u to %s (%u triangles queued, %u rejected; device GPU estimate "
           "%.1f ms, %u records, %u tile references)\n", pcFrames, path, pcr_queued(), pcr_rejected(),
           pcr_gpu_ms(), pcr_gpu_records(), pcr_gpu_refs());
    pcr_gpu_breakdown();
}

int pf_frame_end(void) {
    pcr_end();
    ++pcFrames;
    if (pcCapturePath && (int)pcFrames == pcMaxFrames) pc_capture(pcCapturePath);

    // Show the 640x480 frame scaled to the window, keeping its aspect.
    RECT client;
    GetClientRect(pcWindow, &client);
    int ww = client.right - client.left, wh = client.bottom - client.top;
    int dw = ww, dh = ww * PF_HEIGHT / PF_WIDTH;
    if (dh > wh) { dh = wh; dw = wh * PF_WIDTH / PF_HEIGHT; }
    int dx = (ww - dw) / 2, dy = (wh - dh) / 2;
    // The mouse maps through the same rectangle (window rows run top-down).
    pcView.left = dx; pcView.top = dy; pcView.right = dx + dw; pcView.bottom = dy + dh;
    glViewport(0, 0, ww, wh);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    pcr_blit_to(0, dx, wh - dy - dh, dw, dh);
    SwapBuffers(pcDc);

    ++pcFpsFrames;
    unsigned now = pf_millis();
    if (now - pcFpsStart >= 1000u) {
        pcFpsValue = pcFpsFrames * 1000u / (now - pcFpsStart);
        pcFpsFrames = 0;
        pcFpsStart = now;
        char title[192];
        snprintf(title, sizeof title, "%s - %u fps - %u triangles, %u rejected - device GPU ~%.1f ms",
                 pcTitle, pcFpsValue, pcr_queued(), pcr_rejected(), pcr_gpu_ms());
        SetWindowTextA(pcWindow, title);
    }
    return 1;
}
