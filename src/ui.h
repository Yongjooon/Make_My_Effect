#pragma once
#include "preset.h"
#include <mmsystem.h>

namespace pb {

constexpr int canvasW = 1180, canvasH = 690;
constexpr COLORREF background = RGB(24,25,26), panel = RGB(32,34,35), buttonFace = RGB(39,41,42),
    border = RGB(58,61,62), textMain = RGB(231,233,232), muted = RGB(158,164,163), accent = RGB(119,181,165),
    warning = RGB(219,169,124);
constexpr int targetVolume = 2000, targetTap = 2001, targetProgram = 2002, targetParam = 2100, targetSlot = 2200;
constexpr int cmdOpen = 20, cmdSave = 21, cmdAudio = 22, cmdMidi = 23, cmdStart = 24, cmdTap = 25,
    cmdLoad = 26, cmdMode = 27, cmdRemove = 28, cmdPage = 30, cmdPanel = 40, cmdSelect = 100, cmdSlotOn = 120,
    cmdParam = 300, cmdKnob = 500, cmdTrimIn = 700, cmdTrimOut = 701,
    cmdCutLow = 710, cmdCutHigh = 711, cmdCutSelect = 712, cmdCutLowPlace = 713, cmdCutHighPlace = 714,
    cmdDriveCuts = 715;

struct Hit {
    RECT rect{};
    int id = 0;
    float low = 0, high = 0, step = 0;
    bool knob = false, logHz = false;
};

struct App {
    explicit App(std::filesystem::path folder);
    ~App();
    Graph graph;
    LatencyProbe latencyProbe;
    AudioHost audio;
    Settings settings;
    std::filesystem::path folder, settingsPath, presetPath;
    HWND hwnd = nullptr;
    HMIDIIN midi = nullptr;
    HINSTANCE instance = nullptr;
    HFONT normal = nullptr, small = nullptr, bold = nullptr, heading = nullptr;
    float scale = 1;
    int ox = 0, oy = 0;
    HDC canvas = nullptr;
    HBITMAP image = nullptr, oldImage = nullptr;
    SIZE imageSize{};
    std::vector<Hit> hits;
    Hit picked{};
    int page = 0, view = 0, selection = 0, focused = 0, cutSelection = 0;
    int grabX = 0, grabY = 0;
    float grabPosition = 0;
    bool dragging = false, dirty = false, probing = false;
    double probeDeadline=0;
    std::wstring lastLatencyCheck;
    int learning = 0, calibrate = 0;
    bool momentary = false;
    std::wstring notice = L"Select your ASIO device to start.";
    double noticeUntil = 0;
    std::wstring startingFile;

    LRESULT message(UINT event, WPARAM wp, LPARAM lp);
    void paint(HDC target, RECT client);
    void resize(int width, int height);
    void clearCanvas();
    void fill(RECT rect, COLORREF color);
    void line(int x1,int y1,int x2,int y2,COLORREF color = border);
    void box(RECT rect, COLORREF color, COLORREF edge = border);
    void label(RECT rect, const std::wstring& text, HFONT font, COLORREF color = textMain, UINT align = DT_LEFT);
    void button(RECT rect, int id, const std::wstring& text, bool selected = false);
    void toggle(RECT rect, int id, bool on);
    void knob(int x,int y,int width,int id,const std::wstring& title,float low,float high,
              float step,const std::wstring& valueText,bool logHz=false);
    void parameterKnob(int x,int y,int width,Parameter p);
    void drawStatus();
    void drawSlot(int index, int x, int y, int w);
    void drawEffects();
    void drawDynamics();
    void drawDelayDetail();
    void drawReverbDetail();
    void drawEditor();
    void drawLevels();
    void drawCuts();
    void chooseCuts();
    void dispatch(int id);
    void setKnob(const Hit&,float position,int direction=0);
    float knobValue(int id) const;
    float knobPosition(const Hit&) const;
    void resetKnob(const Hit&);
    int logicalX(int x) const;
    int logicalY(int y) const;
    RECT screenRect(RECT logical) const;

    void chooseAudio();
    void startAudio();
    void beginLatencyTest();
    void pollLatencyTest();
    void stopLatencyTest(const wchar_t* noticeText);
    void saveSettings();
    void chooseMidi();
    bool openMidi(const std::wstring&);
    void midiMessage(DWORD packed);
    void actionMidi(int action, int value, bool momentary);
    void flash(std::wstring text);
    void loadCapture(int slot, bool changeMode);
    void openPreset();
    void savePreset();
    bool loadPreset(const std::filesystem::path&, bool quiet = false);
    void writeReport();
    void initial();
};

std::wstring decimal(float value, int precision = 0);
std::wstring cutName(int target);
double nowSeconds();
} // namespace pb