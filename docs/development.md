# 개발 환경과 검증 절차

[사용법](../README.md) · [포즈 규격](pose.md) · [현재 상태](status.md)

Windows의 PowerShell 7에서 `V:\tools\daz-quick`을 작업 폴더로 사용한다. [daz_simple](https://github.com/lacucaracha421/daz_simple)은 소스와 문서를 관리한다. 설치본을 교체하기 전에는 마지막으로 동작한 DLL의 사본을 프로젝트 외부에 보존한다. 설치 폴더와 사용자 포즈를 빌드 출력으로 사용하지 않는다.

<a id="setup"></a>
## 새 작업 폴더 준비

기존 설치가 있는 PC에서는 [설치본부터 확인](#installed)한다. 다음은 새 PC에 처음 준비하는 순서다.

1. `V:\tools\daz-quick`이 비어 있거나 아직 없을 때 `git clone https://github.com/lacucaracha421/daz_simple.git V:\tools\daz-quick`을 실행하고 해당 폴더로 이동한다. 현재 SDK와 구형 스크립트는 이 절대 경로를 사용한다.
2. [빌드 환경](#build)의 DAZ Studio와 개발 도구를 준비한다. SDK와 Qt 개발 파일은 표의 폴더에 각각 둔다. 플러그인 컴파일에는 모델이 필요하지 않다.
3. DAZ 설치 후 프로젝트 루트에서 `pwsh -NoProfile -File .\layout.ps1`을 실행한다. 이 명령은 DAZ 기본 레이아웃을 읽어 `bridge\Studio.dsx`를 만든다. 기존 파일이 있으면 덮어쓴다.
4. 직접 보유한 변환본의 `Library` 폴더 전체를 `model\Library`에 둔다. 변환본이 없다면 [모델 변환](#model)을 먼저 진행한다. `python -B .\model\validate.py`로 배치한 결과를 확인한다.
5. 아래 빌드 명령으로 만든 패널과 직접 조작 DLL 두 개를 DAZ가 종료된 상태에서 `%APPDATA%\DAZ 3D\Studio6\plugins\`에 설치한다. 기존 DLL이 있다면 [교체와 복구](#install) 절차를 따른다. [실험 창](#lab)에서 먼저 확인한다.
6. 일반 실행용 바로가기는 DAZ 실행 파일을 대상으로 만들고 시작 위치를 실행 파일이 있는 폴더로 둔다. 인자는 `-instanceName TashaPoseSDK -copyAppSettings . -copySessionUI . -noDefaultScene`이다.

저장소를 다시 받아도 개인 포즈와 원본 모델은 복원되지 않는다. `poses\`, 원본 Blender 파일과 텍스처는 별도 보관한다. Git 작업 폴더를 정리할 때 무시된 파일까지 일괄 삭제하지 않는다.

<a id="sources"></a>
## 수정할 곳 찾기

| 작업 | 원본 또는 진입점 |
| --- | --- |
| DAZ 시작·종료, 모델 연결, 카메라, 레이아웃 | [native/plugin.cpp](../native/plugin.cpp)의 `TashaPlugin` |
| 타샤 패널의 관절 매핑, 프리셋, 파일, 실행 취소 | 같은 파일의 `Rig`, `presets`, `run`과 [포즈 규격](pose.md#저장-순서) |
| 마우스 입력과 되돌리기 | [direct.cpp](../native/direct.cpp), [direct.def](../native/direct.def) |
| 뷰포트 클릭 판정, 카메라 회전·이동·확대 | [direct_camera.h](../native/direct_camera.h), [direct.cpp](../native/direct.cpp) |
| 스튜디오 막대와 입력 | [direct_studio_bar.h](../native/direct_studio_bar.h), [direct.cpp](../native/direct.cpp) |
| 손가락·시선·표정·물리·의상·포즈 막대와 입력 | [direct_detail_bar.h](../native/direct_detail_bar.h), [direct.cpp](../native/direct.cpp) |
| 표정 속성·모프와 아래턱 연결 | [direct_expression.h](../native/direct_expression.h), [표정 조절 규격](pose.md#표정-조절) |
| 직접 포즈 파일, 뼈 이름 대조와 실행 취소 | [direct_poses.h](../native/direct_poses.h), [직접 포즈 파일 규격](pose.md#직접-포즈-파일) |
| 의상 골격과 재질 면 구분, 인물별 표시와 실행 취소 | [direct_wardrobe.h](../native/direct_wardrobe.h) |
| 드래그 중 소품 윗면 탐색과 접촉 보정 | [direct_surfaces.h](../native/direct_surfaces.h), [direct_snap.h](../native/direct_snap.h) |
| 신체 눌림 대상, 월드 좌표 변형과 침투 깊이 | [direct_indent.h](../native/direct_indent.h), [direct_pressure.h](../native/direct_pressure.h), [direct_skin.h](../native/direct_skin.h) |
| dForce 대상 판별과 실행, Iray와 공유하는 임시 설정 | [direct_dforce.h](../native/direct_dforce.h), [direct_settings.h](../native/direct_settings.h) |
| 손가락별 굽힘·벌림과 복사 | [direct_fingers.h](../native/direct_fingers.h), [direct_hand.h](../native/direct_hand.h) |
| 눈 관절 연결과 카메라 보기 | [direct_rig.h](../native/direct_rig.h), [direct_gaze.h](../native/direct_gaze.h), [direct_motion.h](../native/direct_motion.h) |
| 뷰포트 모드, 조명과 배경 | [direct_studio.h](../native/direct_studio.h) |
| Iray 품질 설정과 PNG 출력 | [direct_render.h](../native/direct_render.h) |
| 화면 표시와 위치 변환 | [direct_overlay.h](../native/direct_overlay.h), [direct_projection.h](../native/direct_projection.h) |
| 골반·몸통 이동에 따른 관절 고정 | [direct_pelvis.h](../native/direct_pelvis.h), [direct_solver.h](../native/direct_solver.h) |
| 인물 전체 이동, 어깨, 손목·발목 회전과 좌우 복사 | [direct_motion.h](../native/direct_motion.h) |
| 손가락 조작, 수평 맞춤과 바닥 접촉 | [direct_hand.h](../native/direct_hand.h), [direct_contact.h](../native/direct_contact.h), [direct_skin.h](../native/direct_skin.h) |
| 머리·몸통 조작점과 회전 배분 | [direct_body.h](../native/direct_body.h) |
| 인물 선택과 팔다리 회전 | [direct_rig.h](../native/direct_rig.h), [direct_solver.h](../native/direct_solver.h) |
| 패널 배치, 입력, 그리기, 조절 범위 | [ui/panel.h](../ui/panel.h) · 두 실행 방식이 공유하는 Win32/GDI+ 패널 |
| SDK 상태 문구 | [native/panel_status.h](../native/panel_status.h) |
| DLL 빌드와 내보내기 | [native/build.ps1](../native/build.ps1), [native/plugin.def](../native/plugin.def) |
| 간편 화면 | [layout.ps1](../layout.ps1)이 DAZ의 `City Limits Lite.dsx`를 읽어 `bridge\Studio.dsx`를 생성한다. 두 실행 방식이 공유한다. 실험한 간편 화면의 `ViewTool`은 ActivePose(`DzEasyPosingTool`)다. |
| 모델과 텍스처 | [모델 변환](#model) |
| 구형 실행기 | [TashaPose.cpp](../TashaPose.cpp) → [bridge/start.dsa](../bridge/start.dsa) → [bridge/pose.dsa](../bridge/pose.dsa). `runtime\` 아래 세션 파일로 통신한다. |

루트의 [build.ps1](../build.ps1)은 구형 EXE를 빌드하면서 공유 레이아웃도 다시 쓴다. [launch-test.ps1](../launch-test.ps1)은 스크립트 실험용이다. SDK 작업에는 아래의 `native\build.ps1`과 전용 인스턴스를 사용한다.

레이아웃 생성 스크립트만 변경한 경우 `pwsh -NoProfile -File .\layout.ps1`로 다시 생성한다. DLL은 그대로 두고 타샤 간편 화면에 다시 진입한다. 도구 전환은 `MainWindow.getViewportMgr().getActiveTool().className()`으로 확인한다. 직접 조작을 켜면 플러그인이 ActivePose를 선택 도구(DzPickTool)로 바꾼다. 직접 조작을 끄면 자신이 교체한 도구를 복원한다.

<a id="installed"></a>
## 설치본부터 확인

아래 명령은 DAZ를 열거나 닫지 않는다. 플러그인별로 빌드 결과와 설치본의 해시를 비교한다. 이미 실행 중인 프로세스가 언제 어떤 경로에서 DLL을 읽었는지는 프로세스와 시작 로그로 따로 확인한다.

```powershell
Set-Location -LiteralPath 'V:\tools\daz-quick'
foreach ($name in 'dsp_tasha_pose.dll','dsp_direct_pose.dll') {
    $installed = Join-Path $env:APPDATA "DAZ 3D\Studio6\plugins\$name"
    Get-FileHash -LiteralPath ".\build\$name", $installed -Algorithm SHA256 |
        Format-List Path, Hash
}
Get-CimInstance Win32_Process -Filter "Name='DAZStudio.exe'" | ForEach-Object {
    [pscustomobject]@{
        Id = $_.ProcessId
        Instance = [regex]::Match($_.CommandLine, '-instanceName\s+(\w+)').Groups[1].Value
        Plugin = ((Get-Process -Id $_.ProcessId).Modules |
            Where-Object ModuleName -in 'dsp_tasha_pose.dll','dsp_direct_pose.dll').FileName
    }
}
```

DLL은 사용자 공통 경로에 있다. 일반 DAZ에서도 DLL이 로드될 수 있다. `startup`에서 이름이 정확히 `TashaPoseSDK` 또는 `TashaPoseSDKLab`인 경우에만 타샤 작업을 시작한다. 일반 창에서 플러그인 파일이 보이는 것만으로 작업이 시작됐다고 판단할 수 없다.

<a id="build"></a>
## 빌드

검증한 환경은 DAZ Studio 6.26.2026.30901 x64, Daz Studio 6.26+ BETA SDK Latest, Qt 6.10.3 MSVC x64, Visual Studio 2022 C++ 도구다. 버전을 바꿀 때는 DAZ가 제공하는 `Qt6Core.dll` 버전과 로컬 개발 헤더를 대조한다.

| 입력 | 위치 |
| --- | --- |
| DAZ 실행 파일 | `C:\Program Files\DAZ 3D\DAZStudio6\DAZStudio.exe` |
| SDK | `sdk\Content\Daz Studio 6.26+ BETA SDK Latest\` 아래 `include`, `x64\lib`가 필요하다. 문서와 예제도 설치했다면 `docs\index.html`과 `samples\interface\AFirstPlugin\pluginmain.cpp`를 참조한다. |
| Qt 개발 파일 | `sdk\qt\include`, `sdk\qt\lib`, `sdk\qt\mkspecs\win32-msvc` |
| 컴파일러 | 빌드 스크립트가 `vswhere.exe`로 MSVC를 찾고 `VsDevCmd.bat`에서 x64 환경을 준비한다. |

진행 중인 작업을 보존하고 프로젝트 루트에서 실행한다. 스크립트가 `build` 폴더로 바로 이동하므로 처음에는 폴더가 필요하다.

```powershell
if (!(Test-Path -LiteralPath '.\build' -PathType Container)) {
    New-Item -ItemType Directory -Path '.\build' | Out-Null
}
pwsh -NoProfile -File .\native\build.ps1
if ($LASTEXITCODE -ne 0) { throw 'Plugin build failed' }
pwsh -NoProfile -File .\native\build.ps1 -Direct
if ($LASTEXITCODE -ne 0) { throw 'Direct pose build failed' }
Get-FileHash -LiteralPath '.\build\dsp_tasha_pose.dll', '.\build\dsp_direct_pose.dll' -Algorithm SHA256
```

MSVC가 C++17, `/MD`, `/O2`로 `plugin.cpp`와 SDK의 `dzsdkmemorydefines.cpp`를 컴파일한다. `dzcore`, `dzsdkmemory`와 Qt Core, Widgets, Gui, Xml을 연결한다. DLL에는 `getSDKVersion`과 `getPluginDefinition`을 내보낸다. 기본 명령은 패널을 빌드한다. `-Direct`는 대신 `direct.cpp`와 같은 SDK 메모리 소스를 컴파일해 `build\dsp_direct_pose.dll`을 만든다. 설치본은 그대로다.

<a id="install"></a>
## 설치 교체와 복구

1. 설치 교체가 요청된 경우에만 진행한다. 위 조회로 DLL을 사용 중인 모든 창을 확인한다. 사용자 작업을 저장할 수 있게 하고 해당 프로세스가 종료될 때까지 기다린다. 강제로 끝내지 않는다.
2. 기존 설치 DLL과 해시를 플러그인 탐색 폴더 밖에 보관한다. 변경 전 소스와 짝을 맞춰 둔다. 변경된 DLL만 `%APPDATA%\DAZ 3D\Studio6\plugins`에 같은 이름으로 배치한다. 직접 조작만 교체할 때는 패널 DLL을 보존한다. DAZ의 Qt 런타임과 기존 바로가기는 유지한다.
3. 설치본과 빌드본의 SHA-256 일치를 확인한다. 새 실험 창에서 아래 절차로 검증한다. **실험 창도 공통 설치본을 읽는다.** 빌드 폴더의 DLL을 자동으로 시험하지 않는다.
4. 실패하면 실험 로그를 남기고 DLL을 사용하는 창이 안전하게 종료된 뒤 백업본을 원래 위치에 복원한다. 백업 해시와 재시작 로그를 확인한다. 레이아웃이나 모델까지 변경했다면 같은 시점의 파일을 함께 확인한다.

<a id="lab"></a>
## 실험용 실행과 확인

실험 창은 포즈와 인스턴스 설정을 분리한다. 코드, 모델과 `bridge\Studio.dsx`는 일반 SDK 창과 공유한다. 실험용 이름으로 이미 열린 창이 있으면 그 창의 상태부터 확인한다. 다른 DAZ 창이 열려 있으면 작업을 보존하고 종료한 뒤 실험 창 하나만 사용한다. 아래 명령은 사용자가 직접 조작할 새 DAZ 창을 연다.

```powershell
$homeDir = 'C:\Program Files\DAZ 3D\DAZStudio6'
Start-Process -FilePath (Join-Path $homeDir 'DAZStudio.exe') -WorkingDirectory $homeDir -ArgumentList '-instanceName TashaPoseSDKLab -copyAppSettings . -copySessionUI . -noDefaultScene' -PassThru
```

일반 SDK 바로가기는 위 인자에서 `TashaPoseSDKLab` 대신 `TashaPoseSDK`를 사용한다. Welcome이나 다른 모달 창은 닫아야 시작 처리가 이어진다.

| 변경 범위 | 실험 창에서 확인할 동작 | 기대 결과 |
| --- | --- | --- |
| 시작과 모델 | 빈 장면에서 시작 | 타샤 한 명, 편안 자세, 프리셋 4개, 조절값 12개, 표시점 11개가 보인다. ActivePose로 시작한 화면은 직접 조작을 끄면 해당 도구로 돌아간다. |
| 직접 조작 | 손목을 끄는 중 휠 한 칸 → Esc → 다시 드래그 후 놓기 → DAZ 실행 취소 | 깊이가 3.5cm 바뀐다. Esc와 실행 취소 후 각각 시작 자세로 돌아온다. |
| 미세 조절 | **전체**에서 이중 원을 끄는 도중 Ctrl 누르기 → 같은 거리 이동과 휠 한 칸 → Ctrl 놓기 | Ctrl을 누른 동안에만 이동량이 10분의 1로 줄고 깊이는 0.35cm 바뀐다. 한 번에 되돌린다. |
| 머리와 몸통 | 얼굴과 가슴의 원을 각각 대각선으로 끌고 드래그 중 휠 사용 → 두 번 실행 취소 | 머리·목과 척추 회전이 한 동작씩 복원된다. 골반과 발은 이동하지 않는다. |
| 골반 | 이중 원을 아래로 당기며 휠 사용 → 놓기 → Shift를 누르고 끌며 휠 사용 → 두 번 실행 취소 | 양발 위치를 유지한 채 골반 이동과 회전이 각각 적용된다. 두 번 되돌리면 원래 자세로 돌아온다. |
| 개별 고정 | 발목 한쪽을 풀고 골반 이동 → 그쪽 무릎 고정 후 다시 이동 → 손목 한쪽 고정 후 상체 굽힘 | 고정한 관절만 시작 위치에 남고 같은 팔다리에는 고정 표시가 하나만 보인다. |
| 인물 전체 | **전체**로 바꿔 이중 원 이동 → Shift 회전 → **골반**으로 복귀 | 골반과 발의 이동량이 같다. 회전할 때 골반이 기준점이다. 원래 고정 선택이 유지된다. |
| 팔다리 | 손을 앞쪽 위로 뻗고 팔꿈치 마름모를 끈다. 무릎 마름모는 Shift와 함께 끈다. | 어깨가 따라온다. 팔꿈치 방향을 바꾸면 손목이 유지되고 무릎을 더 굽히면 발목이 이동한다. |
| 손발과 손가락 | 손목·발목에서 Shift 드래그와 휠 사용 → 손목에서 Ctrl+Shift 드래그와 휠 사용 → 반대편에 복사 | 관절 중심을 옮기지 않고 회전한다. 손가락을 굽히거나 벌리고 엄지를 접을 수 있다. 복사와 손 모양 변경을 따로 되돌린다. |
| 바닥 | 손발을 바닥 가까이 옮긴 뒤 오른쪽 클릭 메뉴에서 수평 맞춤 → 바닥에 놓기 | 손가락과 신발을 포함한 변형 메시의 최저점과 월드 Y=0의 차이를 확인한다. 관절 중심의 높이와 구분한다. |
| 선택 변경 | 다른 인물을 추가하고 각 인물을 선택한다. | 이름과 표시점이 선택을 따라 이동한다. 여러 인물의 선택을 모두 해제하면 표시점이 사라진다. |
| 클릭과 드래그 | 표시점을 피해 인물과 배경을 왼쪽 클릭 → 배경과 손목을 각각 오른쪽 클릭 → 배경에서 오른쪽 버튼으로 끌기 | 선택과 해제가 작동한다. 배경에서는 DAZ 메뉴가, 손목에서는 관절 메뉴가 열린다. 끌면 메뉴 없이 화면이 이동한다. |
| 카메라와 실행 취소 | 원근 보기와 장면 카메라에서 각각 손목을 옮긴 뒤 빈 곳에서 왼쪽·오른쪽·가운데 버튼으로 차례로 끌기 → 휠 → `Ctrl+Z` | 회전할 때 초점이 유지되고 화면을 옮길 때 카메라 방향이 유지된다. 휠은 한 번만 적용된다. 실행 취소 한 번으로 구도는 유지한 채 원래 자세로 돌아간다. |
| 직접 포즈 | [포즈 저장과 불러오기 검증](#직접-포즈-저장과-불러오기-검증) | `test\native-poses\direct\`의 JSON만 바뀐다. 불러오기 한 건을 한 번에 되돌린다. |
| 표정 | [표정 검증](#표정-검증) | 지원하는 항목만 바뀐다. 시선은 유지하고 한 번에 초기화한다. |
| 타샤 패널 저장 | 인사 → 머리 좌우 회전 37° → 저장 → 중립 → 되돌리기 | 37° 인사로 돌아온다. `test\native-poses\`에 시점별 파일과 `latest.pose`가 생긴다. |
| 타샤 패널 불러오기 | 시선 → 불러오기 | [예시 값](pose.md#저장-순서)과 일치한다. 일반 `poses\`는 바뀌지 않는다. |
| 카메라와 화면 | 얼굴 보기 → 전신 보기 → DAZ 패널 두 번 | 구도와 도구 표시가 바뀌고 포즈가 유지된다. |
| 종료 처리 | 간편 화면에서 패널만 닫기 | 일반 레이아웃이 돌아오고 DAZ 창과 장면이 남는다. |

영향을 받는 행만 확인한다. 타샤 패널의 저장 검사는 실험 폴더의 최근 파일을 갱신한다. 재사용할 값은 미리 보관한다. 기록에는 검사한 DLL의 해시, 인스턴스, 조작 결과와 미확인 범위를 남긴다.

### 직접 포즈 저장과 불러오기 검증

1. 일반 `poses\`와 실험 폴더의 기존 파일 목록, 수정 시각과 SHA-256을 기록한다. `pwsh -NoProfile -File .\native\build.ps1 -Direct`로 빌드한다. [설치 교체](#install) 후 [백그라운드 조작 절차](#복잡한-자세-검증)로 실험 창을 하나만 열고 실제 DLL 경로와 버전을 확인한다.
2. 뷰포트에서 타샤의 인물 전체, 골반, 팔다리, 손가락과 시선을 바꾼다. **포즈**를 접은 채 저장한 뒤 자세를 바꿔 한 번 더 저장한다. 두 파일의 `root`와 `bones`를 저장 직전의 `getRawValue()`와 대조한다. 최신순과 앱 재실행 후 목록을 확인한다.
3. 두 줄을 번갈아 눌러 인물 노드와 모든 뼈의 로컬 입력값, 평가값과 월드 변환을 대조한다. DAZ 이동 단위인 cm에 10을 곱한다. 위치 오차는 0.001mm 미만, 회전 오차는 0.001° 미만이어야 한다. 크기는 불러오기 직전 값과 비교한다. Genesis 9에서는 본체의 눈에 적용되는 보정과 별도 눈 골격의 월드 회전까지 확인한다.
4. **신체 눌림**을 켜고 손이 몸에 닿은 자세와 떨어진 자세를 오간다. 불러오기와 `Ctrl+Z`·`Ctrl+Y` 후 [눌림 검증](#신체-눌림-검증) 절차로 정점 좌표를 대조한다. **직접 포즈 불러오기** 한 건으로 전체 자세가 돌아와야 한다. 다른 골격에 적용할 때는 잠긴 축, 일치하지 않는 뼈와 인물 노드가 그대로인지 확인한다.
5. 짧은 창에서 각 제목을 펼치고 목록을 넘긴다. 다시 실행할 항목이 있는 상태에서 저장, **삭제** 후 `Esc`, **삭제 → 확인**을 차례로 검사한다. 이번 검사에서 만든 파일만 삭제한다. 다시 실행 기록과 기존 파일을 대조하고 장면을 비운 뒤 실험 창을 정상 종료한다.

### 표면 접촉과 dForce 검증

1. 타샤만 있는 실험 장면에서 **물리 · 접촉**을 펼친다. **시뮬레이션 실행**을 눌러 **dForce 대상 없음**이 표시되고 실행 취소 기록이 그대로인지 확인한다. 정적 충돌체만 추가해도 대상 수는 늘지 않아야 한다.
2. 높이를 아는 탁자 위로 손목을 들어 `H`로 손을 편다. **표면 접촉**을 끄고 상판 아래로 끈 뒤 되돌린다. 같은 위치에서 켜고 다시 내려 옆으로 끈다. 상판 범위 안에 있는 변형된 손 정점과 실제 윗면의 최소 높이 차를 비교한다. 발목은 바닥과 계단에서 반복한다. `Ctrl`을 누른 구간의 이동량과 `Esc`, `Ctrl+Z`, `Ctrl+Y` 전후의 뼈 변환값도 확인한다.
3. **전체**로 인물을 내린 뒤 양발을 고정한다. **골반**으로 바꿔 아래로 끌면서 휠로 좌판 쪽으로 옮긴다. 좌판과 등받이가 같은 소품에서도 좌판에 닿는지, 옆으로 밀 때 모서리를 뚫거나 발이 움직이지 않는지 검사한다.
4. 촘촘히 나눈 천의 일부가 탁자 밖으로 나오게 놓는다. DAZ의 `DzAddDForceModifierDynamicSurfaceAction`으로 동적 표면을 추가한다. 첫 실행에서 DAZ가 장치용 커널 준비를 요청하면 준비가 끝난 뒤 결과를 확인한다. **시뮬레이션 실행** 전후로 천의 전체 정점을 읽어 상판 위 간격과 가장자리의 처짐을 측정한다.
5. **시뮬레이션 초기화** 뒤 모든 정점을 계산 전과 대조한다. 두 명령 전후로 현재 시각, 활성 엔진, 설정값과 키 수, 인물과 뼈의 변환값, 실행 취소와 다시 실행 기록이 같은지 확인한다. 다시 실행할 항목을 미리 남겨 두고 실제로 복원되는지도 검사한다.

### 의상 표시 검증

1. `-Direct`로 빌드한 파일과 설치본의 해시를 대조한다. 별도 데스크톱에서 [실험 창](#lab) 하나만 열고 플러그인의 경로와 버전을 확인한다. [의상 판별 기준](pose.md#의상-표시)에 따라 보이는 항목과 실제 노드·면을 대조한다.
2. 타샤의 다섯 항목을 하나씩 끄고 켠다. 일부만 보일 때 **의상**을 접고 **전체**를 눌러 모두 표시한 뒤 다시 눌러 모두 숨긴다. 원본과 평가한 메시의 숨긴 면 수를 구분한다. 전신 피부 변환본에서는 하의를 켠 기본 상태와 **전체** 표시 상태에서 바지 안쪽 피부 10,882면이 자동으로 숨겨지고 하의를 끄면 즉시 드러나는지 확인한다. 재질별 수치의 비트열, 맵 경로, 키 수와 잠금 상태를 전환 전후로 대조한다. 타샤를 두 번 불러온 장면에서는 두 인물의 표시 상태가 독립적인지 확인한다.
3. Genesis 9에 Base Shirt와 Base Shorts를 입힌다. 개별 전환과 **전체** 전환이 눈·속눈썹·눈썹·입 등에 영향을 주지 않는지 확인한다. 같은 구도에서 **Texture Shaded** 화면과 NVIDIA Iray 출력을 각각 비교한다. 타샤는 손목·목걸이·등의 끈을 비교한다.
4. 손으로 옷을 누르고 **신체 눌림**을 켠다. 옷을 숨긴 결과와 그 상태에서 눌림을 껐다 켠 결과의 정점 좌표를 비교한다. `Ctrl+Z`·`Ctrl+Y`로 의상 전환과 직전 관절 조작을 차례로 오가며 표시 상태와 눌림이 함께 복원되는지 확인한다.
5. 뷰포트 높이를 줄여 **의상**과 **물리 · 접촉**을 번갈아 펼친다. 방금 연 항목에 공간을 먼저 배정하는지, 다음 쪽에서 누른 항목과 실제 바뀐 의상이 같은지 확인한다. 장면을 비워 임시 변형이 남지 않았는지 확인하고 정상 종료한다.

### 신체 눌림 검증

[신체 눌림](pose.md#신체-눌림)은 스키닝 후 세분화 전의 월드 좌표에 적용한다. 눌림을 잠시 해제하고 메인 스레드에서 본체와 의상의 `finalize()`를 호출한다. 세분화된 인물과 의상에서는 `DzObject::aboutToFinalize`로 변형된 제어 메시를 복사한다. 의상 평활화 완료 신호는 최대 0.5초 기다린다.

- [부위 캐시](../native/direct_indent.h)는 본체와 의상별로 손·아래팔 가중치 마스크, 재질 번호, 손을 이루는 면과 정점에 연결된 면을 보관한다. 골격·스킨 바인딩·원본 메시와 제어 및 표시 메시의 정점 수, 면 수, 세분화 단계, 토폴로지 세트를 대조한다. 가중치나 메시 구성이 바뀌면 캐시를 무효화한다. 대상이 바뀌거나 눌림을 끄거나 장면을 비우면 캐시를 버린다.
- `Frame::prepare()`는 현재 손 주변의 정점과 인접한 면으로 [눌림 깊이](../native/direct_pressure.h)를 구한다. 병렬 계산에는 복사한 좌표와 읽기 전용 탐색 자료만 사용한다. 접촉점은 원래 순서로 합친다.
- `DzWSModifier::apply()`는 본체에서 이동할 정점과 의상에서 접촉 범위에 든 정점만 순회한다. 의상은 평활화 전후의 이동량을 미리 구한다. 피부가 눌리면서 평활화 결과가 다시 바뀐 정점만 현재 좌표에서 재계산한다. 이 함수에서 장면을 갱신하거나 다른 메시를 불러오면 평가가 중첩될 수 있다.

1. [실험 창](#lab)에서 **신체 눌림**이 꺼져 있는지 확인한다. 타샤의 손을 몸에서 떼고 손목과 팔꿈치를 굽힌다. 스위치를 켜고 끌 때 움직인 정점이 없어야 한다.
2. 뷰포트에서 손가락을 옷과 뺨에 각각 대고 같은 자세에서 스위치를 끈 상태, 켠 상태, 다시 끈 상태의 월드 좌표를 읽는다. 최대 이동량과 영향을 받은 부위를 기록한다. 손과 같은 쪽 아래팔은 움직이지 않아야 한다. 다시 끄면 모든 정점의 부동소수점 값이 비트 단위로 일치해야 한다.
3. Genesis 9에 몸을 따라가는 의상을 입히고 본체와 옷을 따로 측정한다. 손과 옷 사이, 옷과 피부 사이의 겹침을 확인한다. 다른 인물을 선택하면 이전 인물이 복원되고 의상을 선택하면 원래 인물에 다시 적용돼야 한다.
4. 손목·손가락을 끌고 `F`·`G`·`H`·`M`을 사용한다. 자동으로 갱신된 결과를 같은 자세에서 다시 켠 결과와 대조한다. `Esc`, `Ctrl+Z`, `Ctrl+Y` 전후에 뼈의 로컬 값과 월드 변환, 실행 취소와 다시 실행 항목을 비교한다. **직접 조작**을 끄거나 장면을 비운 뒤에는 `DirectPoseBodyIndent`가 남지 않아야 한다.
5. [PNG 렌더](#스튜디오와-png-검증)로 구도와 조명이 같은 두 장을 출력한다. 손끝이 옷에 묻히거나 피부가 옷을 뚫는 곳이 없는지 살핀다. Iray 렌더 뒤에도 뷰포트의 세분화 단계와 정점 좌표를 다시 확인한다.

### 눌림과 표면 접촉 성능 측정

[표면 접촉](../native/direct_snap.h)은 고정하지 않은 손발의 회전으로 접촉 높이를 먼저 추정한다. 골반이 둥근 모서리를 따라 올라갈 때는 직전 이동 방향과 겹치는 거리만큼 높이를 예상한다. 직전 상승량을 넘지 않으며 반대로 끌 때는 적용하지 않는다. 예상 위치에서 실제 메시를 평가하고 고정점과 지지면을 확인한다.

1. 두 버전의 소스 복사본에 같은 타이머를 넣고 같은 최적화 옵션으로 빌드한다. 실험 창은 한 번에 하나만 실행한다. 측정값 기록은 타이머를 멈춘 뒤에 한다. 배포본은 계측 없이 다시 빌드해 설치 경로, 버전과 SHA-256을 확인한다.
2. 타샤의 옷과 Genesis 9의 셔츠·반바지를 누른 자세에서 처음 켠 비용과 같은 자세를 다시 평가한 비용을 나눈다. `Frame::prepare()`의 시간에는 비동기 평활화 대기가 포함되지 않는다. `apply()`는 부위별 호출 한 번을 잰다. 의상은 한 번 갱신할 때 여러 번 호출될 수 있다. 세분화 단계를 바꿨다면 같은 순서로 바꾼 기준 좌표와 대조한다.
3. 같은 구도에서 고정하지 않은 손을 탁자로 내리고 옆으로 끈다. 양발을 고정하고 좌판에 앉힌 뒤 골반을 아래로 누르고 옆으로 끈다. 입력 한 번당 `SurfaceSnap::move()` 시간과 장면 갱신 횟수를 기록한다. 장면 갱신과 메시 평가를 포함하고 입력 사이의 대기 시간은 뺀다. 둥근 모서리에서는 좌판의 실제 삼각형과 정점 사이의 간격을 잰다. 반대로 끌고 위로 들어 올릴 때에도 발목 고정이 유지되는지 확인한다.

### 표정 검증

1. `-Direct`로 빌드하고 [설치본](#install)의 해시를 대조한다. [별도 데스크톱](#복잡한-자세-검증)에서 실험 창 하나만 열어 로드한 DLL 경로와 버전을 확인한다.
2. 타샤와 Genesis 9의 본체 속성, 머리의 별칭, `DzObject`의 모프와 아래턱 뼈를 [연결표](pose.md#표정-조절)와 대조한다. Blender 원본의 표정 목록과 변환된 DAZ 자산을 구분한다. 지원하지 않는 줄을 끌어도 값과 실행 취소 기록이 그대로인지 확인한다.
3. **카메라 보기**를 누르고 **표정**에서 슬라이더를 하나씩 움직인다. 모프는 `DzMorph::getValueControl()`에서 읽는다. 본체의 `getRawValue()`와 보정 후 `getValue()`를 구분하고 눈동자 회전, 선택하지 않은 인물의 자세와 추종 골격을 확인한다. 연동된 머리카락은 평가가 끝난 뒤 비교한다.
4. 드래그 중 `Esc`, 오른쪽 클릭과 인물 전환으로 취소한다. 입 벌림을 잠근 채 **초기화**를 누른다. 잠금을 해제하고 접힌 제목에서도 초기화한다. 드래그와 초기화를 각각 `Ctrl+Z`·`Ctrl+Y` 한 번으로 되돌리고 다시 적용한다.
5. 손끝을 뺨에 대고 [신체 눌림](#신체-눌림-검증)을 켠다. 표정 조절과 초기화 전후의 정점 좌표를 스위치를 껐다 켠 결과와 대조한다. 넓은 창과 짧은 창에서 여섯 항목을 번갈아 열고 슬라이더 양 끝과 초기화 버튼을 확인한다.
6. 같은 구도와 조명에서 표정 전후의 얼굴을 Iray로 렌더한다. [직접 포즈](#직접-포즈-저장과-불러오기-검증)를 불러오면 타샤의 아래턱 회전은 복원되고 Genesis 9의 표정 입력은 불러오기 직전 값이 유지되는지 확인한다. 이번에 만든 실험용 포즈만 삭제하고 장면을 비운 뒤 실험 창을 정상 종료한다.

### 손가락과 시선 검증

1. [백그라운드 조작 절차](#복잡한-자세-검증)로 실험 창 하나만 연다. 타샤와 Genesis 9을 선택할 때마다 막대의 인물 이름과 [손가락·시선](../README.md#손가락과-시선) 조작 가능 여부를 확인한다. 인물의 관절값은 뷰포트 입력으로만 바꾼다.
2. 다섯 손가락을 하나씩 굽히고 벌린다. 끝마디와 엄지 맞섬도 조절한다. 선택한 손가락 이외의 회전, 손목과 팔, 반대 손, 다른 인물의 값이 유지되는지 확인한다. **반대 손에 복사** 전후에는 대응하는 마디의 로컬 회전을 대조한다. **손 초기화** 후에는 해당 손가락만 기본값이어야 한다.
3. 정면에서 비껴난 카메라로 **카메라 보기**를 누른다. 각 눈의 기본 방향을 월드 회전으로 변환한 뒤 눈 중심에서 카메라로 향하는 벡터와 비교한다. 가동 한계 안에서 두 눈이 같은 지점을 봐야 한다. Genesis 9에서는 `getRawValue()`와 `getValue()`를 구분하고 추종 골격의 눈도 확인한다.
4. 패드를 옆과 위로 끌고 바깥까지 움직인 뒤 **정면**을 누른다. [가동 범위](pose.md#시선-방향), 머리와 몸통의 회전, 눈 기본값의 복원을 확인한다. 눈 회전에 연동된 눈꺼풀은 골격에 따라 움직일 수 있다.
5. 각 동작 뒤 뷰포트에 `Ctrl+Z`, `Ctrl+Y`를 보내기 전후 인물과 뼈의 위치·회전·크기를 대조한다. `Esc` 취소는 실행 취소 항목을 추가하지 않아야 한다. 손 모양과 구도를 고정한 채 카메라 보기와 수동 시선을 아래 절차로 렌더해 눈동자 방향을 비교한다.

### 스튜디오와 PNG 검증

1. 아래 [백그라운드 조작 절차](#복잡한-자세-검증)로 실험 창 하나만 연다. [스튜디오 막대](../README.md#스튜디오와-png-렌더)의 버튼에 직접 클릭을 보낸다. 스크립트는 장면 준비와 상태 확인에 쓴다. 스크립트에서 직접 렌더한 결과는 버튼 검증에 포함하지 않는다.
2. 막대를 접고 **Iray 보기**를 켰다가 끈다. 활성 3D 뷰포트의 `getUserDrawStyle()`과 `captureImage()`로 **Texture Shaded → NVIDIA Iray → Texture Shaded** 전환을 확인한다. Iray를 처음 열면 DAZ가 자체 환경과 톤 매핑 노드를 추가할 수 있다.
3. **소프트 → 림 조명 → 주광 → 장면 기본** 순서로 전환한다. `DAZQuick.DirectPose.Studio` 태그가 있는 조명은 차례로 2개, 3개, 2개, 0개다. 환경 노드가 없으면 플러그인이 임시로 만든다. 원래 장면에 환경 노드가 있었다면 노드와 설정을 보존한다. 이름이 겹치는 별도 조명과 소품, 배경 텍스처가 그대로인지 확인한다. 추가한 조명 아래에 다른 노드를 연결하면 해당 노드를 분리하기 전까지 전환을 막는다.
4. 두 품질에서 **PNG 렌더**를 누른다. `DzRenderMgr`에 현재 프레임용 `DzRenderOptions` 사본을 넘긴다. **미리보기**는 긴 변 1,280픽셀, 최대 64샘플과 90초다. **최종**은 긴 변 2,560픽셀, 최대 2,048샘플과 1,200초다. 최종 수렴 목표는 98.5%다. 시간이나 샘플 한도에 먼저 도달할 수 있다.
5. DAZ는 취소해도 중간 이미지를 쓸 수 있다. `renders\` 아래 임시 폴더에서 렌더하고 성공한 파일만 `yyyyMMdd-HHmmss-zzz.png`로 옮긴다. 완료와 **Cancel** 직후에 파일 목록, 렌더 설정과 막대 상태를 대조한다. 검증용 사본은 `test\`에 둔다.
6. **투명 배경**을 켜고 화면 모서리가 빈 구도로 한 장 더 렌더한다. 원본 PNG에서 배경 알파 0, 인물 내부 255와 경계의 중간값을 각각 확인한다. PNG 형식이나 알파 채널의 존재만으로 투명도를 판정하지 않는다.
7. 관절을 한 번 움직인 뒤 위 조작 전후 인물과 뼈의 위치·회전, `UndoStack`의 인덱스와 실행 취소·다시 실행 항목을 대조한다. `Ctrl+Z`로 관절만 되돌린 뒤 조명과 렌더를 다시 사용하고 `Ctrl+Y`로 같은 자세가 복원되는지 확인한다.

### 복잡한 자세 검증

1. 자동으로 조작할 때는 사용자 화면으로 전환하지 않는 별도 Windows 데스크톱에서 실험 창을 연다. 대상 프로세스와 뷰포트 창을 확인하고 해당 창에만 마우스·휠·키 입력을 전달한다. 전역 입력이나 강제 활성화를 사용하지 않는다.
2. 장면에 바닥과 의자를 놓는다. 표시점으로 양발, 골반, 상체와 손을 차례로 조작한다. 옆에서 좌판과 엉덩이, 신발과 바닥의 간격을 확인한다. 다음에는 의자를 치우고 발목을 돌려 다리를 깊게 접는다. 골반과 몸통을 굽힌 뒤 두 손을 바닥에 짚는다.
3. 스크립트는 소품 배치, 인물 선택, 카메라 조절, 측정과 렌더에 사용한다. 인물의 위치나 관절값을 직접 쓰지 않는다. DAZ 렌더 관리자로 사선과 옆면 PNG를 만들고 렌더 전후 관절값을 비교한다. 실험용 파일은 `test\`에만 둔다.
4. 다른 골격에서도 인물 전환, 가동 한계, 취소와 실행 취소를 확인한다. 고정된 축은 동작 전후 값이 같아야 한다. 특정 인물의 메시 접촉 결과를 다른 골격에 그대로 적용하지 않는다.

## 시작과 오류 진단

[플러그인](../native/plugin.cpp)은 시작·모달·장면 로딩이 끝날 때까지 기다린다. 장면에 노드가 하나라도 있으면 모델을 추가하지 않고 시작을 건너뛴다. 빈 장면에서는 `model\Library`를 매핑하고 `Tasha.duf`의 `Tasha` 뼈대를 연결한다. 일반 레이아웃을 인스턴스별 `tasha-standard.dsx`로 저장한 뒤 간편 화면과 편안 자세를 적용한다.

로그 경로에 대괄호가 있어 `-LiteralPath`를 쓴다. 아래는 실험용이다. 일반 SDK 기록은 폴더명에서 `Lab`을 뺀다.

```powershell
$log = Join-Path $env:APPDATA 'DAZ 3D\Studio6 [TashaPoseSDKLab]\log.txt'
Select-String -LiteralPath $log -Pattern 'Daz Studio .* starting|dsp_(tasha|direct)_pose\.dll|TashaSDK:|DirectPose:' |
    Select-Object -Last 20 -ExpandProperty Line
```

| 관찰 | 확인할 항목 |
| --- | --- |
| DLL 로드 메시지만 있고 `TashaSDK: startup`이 없음 | 최근 시작 시각, 인스턴스 이름과 바로가기 대상을 확인한다. |
| `startup` 후 멈춤 | Welcome, 모달 대화상자나 장면 로딩이 끝났는지 확인한다. |
| Genesis 9을 추가할 때 `DzDsonCharacterLoadOptionsDlg` 경고 뒤 종료됨 | `-noPrompt` 없이 실험 창을 실행한다. **Character Load Options**가 열리면 추가 항목 설정을 확인하고 **Accept**를 누른다. |
| `startup skipped - occupied scene` | 기존 장면을 보존하고 빈 실험 창을 사용한다. 현재 창의 장면을 지워도 시작 절차가 자동으로 반복되지 않는다. |
| `missing model or rig` | 고정 루트, DUF와 그 하위 리소스, `Tasha` 노드 및 필수 뼈 이름을 대조한다. |
| `layout save failed` 또는 `panel creation failed` | 인스턴스 설정 폴더의 쓰기 가능 여부 또는 Win32 패널 생성 지점을 각각 확인한다. |
| `ready` 이후 조작이 반영되지 않음 | 모달 창과 모델 교체 여부를 확인한다. 기존 리그가 사라지면 자동으로 새 리그에 연결하지 않는다. 실험 창은 명령별 상태와 12개 값도 기록한다. |

`TashaSDK: ready`는 패널 초기화, `DirectPose: ready`는 직접 조작 도구의 연결 기록이다. 실제 구도와 레이아웃은 화면에서도 확인한다. CMS 연결, 계정 로그인과 SDK 로드는 서로 다른 상태다. [설치 이력](status.md)을 확인하고 플러그인 오류를 진단할 때 설치 관리자를 다시 실행하지 않는다.

<a id="model"></a>
## 모델 변환

기존 라이브러리를 점검할 때는 프로젝트 루트에서 다음 명령만 실행한다. 정점과 면 참조, 가중치 합, 텍스처 파일, 재질 이름과 UV 참조를 검사한다. Python의 `assert`를 사용하므로 최적화 옵션은 끈다.

```powershell
python -B .\model\validate.py
```

모델을 다시 만들 때만 다음 절차를 사용한다. 입력은 사용자 제공 `Tasha (Ace Combat 8) 2.0.7z`에서 꺼낸 Blender 파일과 `textures` 폴더다. [extract.py](../model/extract.py)는 보이는 메시와 `Tasha Armature`를 읽고 뼈와 가중치를 변환한다. [convert.py](../model/convert.py)는 `mesh.json`과 원본 텍스처를 조합한다. 두 스크립트는 자기 파일이 있는 폴더에 결과를 쓴다.

**별도 빈 작업 폴더**에 `model` 하위 폴더를 만들고 세 Python 파일과 `Tasha (Ace Combat 8) 2.0` 원본 폴더를 같은 구조로 복사한다. 다음 명령은 그 별도 작업 폴더에서만 실행한다. 기존 텍스처 파일은 변환기가 덮어쓰지 않으므로 새 출력 폴더를 쓴다.

```powershell
& 'C:\Program Files\Blender Foundation\Blender 5.2\blender.exe' --background --disable-autoexec '.\model\Tasha (Ace Combat 8) 2.0\Tasha AC8 2.0.blend' --python-exit-code 1 --python '.\model\extract.py'
if ($LASTEXITCODE -ne 0) { throw 'Model extraction failed' }
python -B .\model\convert.py
if ($LASTEXITCODE -ne 0) { throw 'Model conversion failed' }
python -B .\model\validate.py
```

`Library` 전체가 한 세트다. 그 안에 `Tasha.duf`, `data\QuickStudio\Tasha\Tasha.dsf`, `data\QuickStudio\Tasha\UV\Default.dsf`와 `Runtime\Textures\QuickStudio\Tasha\`의 맵을 함께 둔다. 구조 검사가 통과해도 발목과 신발 경계, 옷, 머리카락과 팔꿈치 변형은 화면에서 확인한다. 실험 인스턴스도 기본적으로 기존 라이브러리를 열므로 별도 출력의 검증 결과를 설치본 결과와 구분한다.
