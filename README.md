# Make_My_Effect

제작: **jooncode**

서피스 프로 2에서 실시간으로 기타를 연주하기 위한 Windows x64 모노 페달보드입니다. UR22C의 Yamaha Steinberg USB ASIO 드라이버와 48 kHz로 동작합니다. 설치나 로그인 없이 모델을 로컬에서 엽니다.

## 실행

1. 프로젝트의 dist 폴더에서 MakeMyEffect.exe를 실행합니다. 다른 PC에는 dist/MakeMyEffect-win-x64.zip을 옮겨 쓰기 가능한 폴더에 압축을 풉니다. 그 PC에는 오디오 인터페이스에 맞는 64비트 ASIO 드라이버가 필요합니다.
2. 기타를 UR22C Input 2에 연결하고 HI-Z를 켭니다. 인터페이스의 MIX 노브는 DAW 쪽으로 두면 앱에서 처리한 소리만 들립니다. GENOME이나 DAW가 인터페이스를 점유 중이면 먼저 닫습니다.
3. Amp 카드를 누른 뒤 Open .nam으로 앰프+캐비닛 캡처를 엽니다. Drive 1–4 카드는 직렬로 연결된 페달 캡처 슬롯이며 각 슬롯을 개별로 켭니다. 모델 파일은 카드에 끌어다 놓아도 됩니다.
4. Settings → Audio Setup에서 Yamaha Steinberg USB ASIO, Input 2, Main Output 1을 선택합니다. Duplicate mono to를 Output 2로 두면 같은 모노 신호가 양쪽에서 들립니다. 256 samples에서 Start Audio를 누릅니다. 상단에는 드라이버가 실제로 연 버퍼가 표시됩니다.
5. 앰프와 드라이브를 켠 뒤 Delay 및 Reverb를 켭니다. 전체 음량은 신호도 오른쪽의 Out을 눌러 조절합니다. 화면 왼쪽과 오른쪽에서 입력과 출력 피크를, 하단에서 버퍼 부하를 확인합니다.

Tone3000 모델 파일은 패키지에 포함하지 않습니다. 가지고 있는 Super Reverb 파일을 앱에서 열면 그 파일에 들어 있는 A2 Lite가 선택됩니다. Lite와 Full이 둘 다 들어 있는 파일은 슬롯의 설정에서 전환할 수 있습니다. 표준 A2 Lite/Full WaveNet과 이들을 포함한 48 kHz SlimmableContainer를 지원합니다.

## 신호 경로와 조작

    입력 → 게이트 → 컴프레서 → NAM 드라이브 1–4 → NAM 앰프+캐비닛
         → 클린 부스트 → 익스프레션 볼륨 → 모노 코러스

    코러스 출력 ─┬─ 원음 ─────────────────────────┐
                 └─ Delay (Kill Dry · Wet Mix) ───┴─ 1차 합산
    1차 합산 ────┬─ 원음 + 딜레이 ──────────────────┐
                 └─ Reverb (Kill Dry · Wet Mix) ──┴─ 2차 합산 → 출력

- 신호 경로에서 블록을 누르면 하단에 해당 이펙터의 컨트롤만 표시됩니다. 카드의 On/Off는 해당 이펙터를 켜거나 끕니다.
- Gate 앞의 In은 보드 전체의 입력 레벨, 리버브 합산 뒤의 Out은 최종 출력 레벨입니다. 페이더의 0 dB는 원래 레벨이고, 맨 아래는 Mute입니다. 값은 프리셋에 저장됩니다.
- 드라이브 카드의 Input Trim/Output Trim은 캡처에 들어가는 레벨과 나오는 레벨입니다. NAM Amp 카드는 Gain, Bass, Middle, Treble, Volume 노브를 엽니다. Gain은 NAM 입력을 밀고, Bass/ Middle/ Treble은 캡처 뒤에서 각각 125 Hz, 750 Hz, 3.2 kHz를 기준으로 ±12 dB 조절합니다. Volume은 그 뒤의 레벨입니다. 캡처 파일은 실제 앰프의 특정 설정에서 만들어진 소리를 담고 있습니다.
- 노브는 위아래로 드래그하거나 마우스 휠로 바꿉니다. Tab으로 선택한 뒤 방향키로 조절할 수 있고, 더블클릭이나 Home으로 기본값에 돌아갑니다.
- 드라이브나 이펙터를 선택한 뒤 Low / High Cut을 엽니다. Low Cut은 20–3,200 Hz, High Cut은 400–20,000 Hz 범위이며, 각각 Off와 Before/After를 선택합니다. 딜레이·리버브에서는 위치가 Send/Return으로 표시되며 효과음만 걸러집니다. 두 컷은 끈 상태로 시작하고 각 프리셋에 저장됩니다.
- 신호도의 첫 번째 +는 딜레이, 두 번째 +는 리버브의 Wet 페이더를 엽니다. 위로 올릴수록 해당 효과음이 더해집니다. 첫 번째 페이더를 0%로 내리면 딜레이가 빠지고, 두 번째를 0%로 내리면 리버브가 빠집니다. 두 페이더 모두 0%면 원음만 출력합니다.
- 디지털 딜레이의 Tap Tempo는 화면 버튼, 키보드 T, 또는 MIDI로 사용할 수 있습니다. 박자 버튼은 8분·점8분·4분·점4분을 순환합니다. Feedback은 반복음 감쇠, Repeat Limit은 반복 횟수 상한입니다. Character 화면은 TimeLine의 Digital 계열에서 참고한 반복음 Filter, Grit, Smear와 변조 속도·깊이를 제공합니다. 이 제어값은 반복음에 적용됩니다.
- 딜레이 합산 뒤의 신호가 항상 리버브로 들어갑니다. 이전 프리셋의 딜레이·리버브 Mix 값을 각 Wet 페이더로 불러옵니다. 기존 Main Level과 Master 값은 적용되지 않습니다. Space 화면에서는 BigSky의 Hall·Shimmer 계열을 참고한 Concert/Arena, Pre-delay, Mod를 조절합니다. Shimmer는 두 보이스의 피치, Amount, Input/Regenerate/Input + Regen을 선택합니다. 피치가 0이면 해당 보이스는 Off입니다. 딜레이와 리버브를 끄거나 볼륨을 내린 뒤 기존 잔향은 감쇠합니다.
- Gate에서 Threshold로 게이트가 열리는 지점을, Hold로 닫기 전 대기 시간을, Fade로 닫히는 속도를 조절합니다. 컴프레서의 Sustain 모드는 BOSS CS-2에서 참고한 Sustain, Attack, Level을 제공하며 Attack을 올리면 피킹 앞부분이 더 남습니다. Studio 모드에서는 문턱값·비율·어택·릴리스·메이크업을 직접 조절합니다.
- Boost에서 앰프 뒤 레벨을 0–18 dB 범위에서 0.5 dB 단위로 설정합니다. Volume은 MIDI 페달 위치를 로그 테이퍼로 적용하며, 절반에서 약 -21 dB, 뒤꿈치에서 무음, 끝까지 밟으면 0 dB입니다. 이전 프리셋에서 드라이브 1–4와 앰프, 이펙터 설정을 불러옵니다. 이전 버전의 Drive 5–6 슬롯은 제외됩니다.
- Settings → MIDI Setup → MIDI input에서 컨트롤러를 선택합니다. 페달을 선택하고 하단의 MIDI Learn을 누른 뒤 풋스위치를 누르면 해당 페달의 On/Off가 할당됩니다. 옆 메뉴의 Learn direct On/Off는 MIDI 값의 높고 낮음에 따라 켜고 끕니다.
- Volume의 MIDI Learn 옆 메뉴에서 Learn expression (CC)을 선택하면 익스프레션 볼륨을 할당합니다. Settings → MIDI Setup에는 heel/toe 보정과 프리셋용 Bind Program Change가 있습니다. Delay와 Reverb의 MIDI 메뉴에서는 탭 템포와 Hall/Shimmer도 할당할 수 있습니다.
- Save Preset은 모델 경로와 모든 조절값을 저장합니다. Open Preset으로 복원합니다. 프리셋과 하위 폴더에 모델을 같이 놓고 저장하면 그 안의 파일은 상대 경로로 기록됩니다. MIDI 바인딩과 드라이버 설정은 실행 파일 옆의 MakeMyEffect.settings.json에 저장합니다.

## 서피스 테스트

먼저 앰프 Lite 하나를 켜고 소리가 정상인지 확인합니다. 같은 256샘플 설정에서 드라이브 세 개, 컴프·게이트, 딜레이와 쉬머를 켜고 연주합니다. 그 상태로 페달을 조작하고 화면을 켜 둔 채 점검합니다. 안정적이면 128샘플도 비교합니다. ASIO 드라이버 설정 때문에 원하는 버퍼와 실제 버퍼가 다를 수 있으므로 화면 상단의 실제 값을 기준으로 봅니다.

우측 상단 DSP와 하단 Buffer는 현재 버퍼 처리율입니다. 100%는 오디오 버퍼 한 개를 처리하는 데 쓸 수 있는 시간 전체를 뜻합니다. 하단 Peak는 카운터를 초기화한 뒤의 최대값입니다. Overruns는 앱이 버퍼 시간 예산을 넘긴 횟수이고, Driver는 드라이버가 보고한 overload/resync 횟수입니다. Gap은 오디오 콜백의 시작 간격이 버퍼 간격보다 크게 늘어난 횟수입니다. 기준은 버퍼 시간의 절반과 0.4ms 중 더 큰 만큼을 넘긴 경우입니다. Gap 수치만으로 실제 드롭아웃을 확정할 수는 없습니다.

왼쪽 Input 게이지는 앱의 입력 페이더 뒤 레벨을 표시합니다. PEAK는 인터페이스에서 들어온 신호가 0 dBFS 근처까지 도달했음을 뜻합니다. 오른쪽 Output 게이지의 CLIP은 최종 출력이 디지털 한계를 넘겼다는 뜻입니다. Settings → Audio Setup → Reset performance counters로 표시를 지울 수 있습니다.

ASIO reported는 드라이버가 보고한 입력·출력 지연 합계입니다. 실제 왕복 지연을 재려면 Settings → Audio Setup → Measure round trip을 선택합니다. 앱이 기타 모니터링을 멈춘 상태에서 화면에 표시된 라인 출력과 라인 입력 1을 케이블로 연결합니다. 스피커를 음소거하고 UR22C의 MIX는 DAW 쪽 끝에 둔 뒤 dspMixFx의 Loopback을 끕니다. 테스트는 약 2초간 작은 펄스만 출력합니다. 결과를 확인한 다음 케이블을 분리하고 기타 모니터링을 다시 시작합니다. Settings → Audio Setup → Save performance report에는 콜백 간격, 입력·출력 클립, 마지막으로 측정한 왕복 지연이 기록됩니다.

256샘플에서 끊김이 없으면 128샘플을 비교하고, 지연 차이가 느껴지면 64샘플로 낮춰 시험합니다. 32샘플은 같은 장비와 프리셋으로 더 긴 리허설에서 안정성이 확인될 때 사용합니다. UR22C의 ASIO 패널에서 Standard와 Low Latency 모드를 따로 비교할 수 있습니다. [UR22C 작동 매뉴얼](https://download.steinberg.net/downloads_hardware/UR-C/Manuals/UR22C_Operation_Manual_English.pdf#page=6)

MakeMyEffectCheck.exe는 오디오 인터페이스 없이 NAM과 이펙트의 처리 시간만 비교할 수 있습니다.

    MakeMyEffectCheck.exe --benchmark "앰프.nam" "드라이브1.nam" "드라이브2.nam" "드라이브3.nam" "드라이브4.nam"
    MakeMyEffectCheck.exe --self-test "앰프.nam" "검증용.myeffect"

벤치마크는 48 kHz에서 32·64·128·256샘플 버퍼를 비교합니다. 각 설정에서 워밍업 후 6,000개 블록의 중앙값, p99/p99.9, 최대 처리 시간과 시간 초과 횟수를 출력합니다. 쉬머와 딜레이 12회 반복, 앰프 EQ와 이펙터 컷도 켭니다. 드라이브 파일이 없으면 앰프 캡처의 독립 인스턴스를 사용합니다. 이 수치는 DSP 처리 시간이고 실제 ASIO 왕복 지연은 Settings → Audio Setup → Measure round trip에서 측정합니다.

## 소스와 빌드

Windows x64 MinGW-w64 GCC가 필요합니다. 저장소에서 아래처럼 빌드할 수 있습니다. CompilerBin을 생략하면 PATH의 gcc.exe와 g++.exe를 사용합니다.

    powershell -NoProfile -File .\build.ps1 -CompilerBin C:\path\to\w64devkit\bin

프로그램은 C++와 Win32/GDI로 작성했습니다. ASIO 콜백은 미리 할당한 메모리로 처리하며, NAM 모델을 읽는 작업은 UI 스레드에서 수행합니다. A2 엔진이 CPU에 맞는 x86 SIMD 구현을 선택합니다. 비활성 NAM과 꼬리가 끝난 공간계는 처리 비용을 줄이도록 건너뜁니다. ASIO 출력에는 별도 룩어헤드 버퍼를 추가하지 않습니다. 설정이 그대로면 오디오 버퍼마다 게인과 주요 제어 계수를 다시 계산하지 않습니다. 연속 MIDI 익스프레션 값은 오디오에 바로 적용하고 화면 갱신은 초당 약 30회로 묶습니다.

이펙트 조작과 질감의 설계 참고 자료는 [BOSS CS-2 설명서](https://cdn.roland.com/assets/media/pdf/CS-2_OM.pdf), [Strymon TimeLine 설명서](https://www.strymon.net/manuals/TimeLine_UserManual_REVF.pdf), [Strymon BigSky 설명서](https://www.strymon.net/manuals/BigSky_UserManual_RevD.pdf)입니다. 오디오 처리는 이 프로젝트의 모노 DSP 구현입니다.

프로젝트 코드 및 배포 실행 파일은 GPL-3.0-only로 제공합니다. ASIO SDK는 해당 SDK의 GPLv3 옵션을 사용합니다. TONE3000 NAM A2 Engine과 JSON 라이브러리의 저작권 및 라이선스는 third_party 폴더에 있습니다.