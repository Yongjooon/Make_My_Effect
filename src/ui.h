#pragma once
#include "preset.h"
#include <mmsystem.h>
#include <initializer_list>

namespace pb {

constexpr int canvasW = 1180, canvasH = 690;
constexpr COLORREF background = RGB(24,25,26), panel = RGB(32,34,35), buttonFace = RGB(39,41,42),
    border = RGB(58,61,62), textMain = RGB(231,233,232), muted = RGB(158,164,163), accent = RGB(119,181,165),
    warning = RGB(219,169,124);
constexpr int targetVolume = 2000, targetTap = 2001, targetProgram = 2002, targetParam = 2100, targetSlot = 2200,
    targetAmp = targetSlot + 6; // Keep saved amp MIDI bindings compatible with earlier releases.
constexpr int cmdOpen = 20, cmdSave = 21, cmdSettings = 22, cmdStart = 24, cmdTap = 25,
    cmdLoad = 26, cmdMode = 27, cmdRemove = 28, cmdEffect = 40, cmdEffectOn = 60,
    cmdControls = 80, cmdDetail = 81, cmdCuts = 82, cmdMidiLearn = 83, cmdMidiOptions = 84,
    cmdSelect = 100, cmdSlotOn = 120,
    cmdParam = 300, cmdKnob = 500, cmdTrimIn = 700, cmdTrimOut = 701,
    cmdCutLow = 710, cmdCutHigh = 711, cmdCutLowPlace = 713, cmdCutHighPlace = 714;

enum class Effect { Capture, Gate, Compressor, Boost, Volume, Chorus, Delay, Reverb,
                    DelayReturn, ReverbReturn, Input, Output, Count };
enum class ControlPage { Controls, Detail, Cuts };

constexpr RECT inputMeterArea{24,125,96,620}, outputMeterArea{1084,125,1156,620};
constexpr RECT dspUsageArea{1047,14,1156,49}, statusArea{0,630,canvasW,canvasH};

struct Hit {
    RECT rect{};
    int id = 0;
    float low = 0, high = 0, step = 0;
    bool adjustable = false, logHz = false, fader = false;
    static constexpr int trackInset = 10;

    float faderPositionAt(int y) const noexcept {
        return static_cast<float>(rect.bottom-trackInset-y)/(rect.bottom-rect.top-2*trackInset);
    }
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
    int selection = ampSlot, focused = 0;
    Effect effect = Effect::Capture;
    ControlPage controlPage = ControlPage::Controls;
    int grabX = 0, grabY = 0;
    float grabPosition = 0;
    bool dragging = false, dirty = false, probing = false, metersRunning = false, midiPaintPending = false;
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
    void drawDspUsage();
    void drawStatus();
    void drawMeter(RECT area, bool input);
    void drawSlot(int index, int x, int y, int width);
    void drawEffectCard(Effect kind, int x, int y, int width, const wchar_t* caption, const std::wstring& value);
    void drawSignalChain();
    void drawEndpoint(Effect kind, int x, int y, const wchar_t* text);
    void drawControlPanel();
    void drawParameterRow(std::initializer_list<Parameter> knobs);
    void drawEffectControls();
    void drawDelayDetail();
    void drawReverbDetail();
    void drawCaptureControls();
    void drawCuts(int target);
    void drawFader(Parameter parameter);
    void selectEffect(Effect kind);
    void selectCapture(int index);
    int selectedCutTarget() const noexcept;
    void dispatch(int id);
    void setControl(const Hit&,float position,int direction=0);
    float controlValue(int id) const;
    float controlPosition(const Hit&) const;
    void resetControl(const Hit&);
    int logicalX(int x) const;
    int logicalY(int y) const;
    RECT screenRect(RECT logical) const;

    void chooseSettings();
    void startAudio();
    void beginLatencyTest();
    void pollLatencyTest();
    void stopLatencyTest(const wchar_t* noticeText);
    void saveSettings();
    int selectedMidiTarget() const noexcept;
    void chooseMidiOptions();
    void beginMidiLearn(int target, bool followsSwitch = false);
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
Parameter effectPower(Effect effect) noexcept;
double nowSeconds();
} // namespace pb