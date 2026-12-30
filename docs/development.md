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
5. 아래 빌드 명령으로 만든 DLL을 DAZ가 종료된 상태에서 `%APPDATA%\DAZ 3D\Studio6\plugins\`에 설치한다. 기존 DLL이 있다면 [교체와 복구](#install) 절차를 따른다. [실험 창](#lab)에서 먼저 확인한다.
6. 일반 실행용 바로가기는 DAZ 실행 파일을 대상으로 만들고 시작 위치를 실행 파일이 있는 폴더로 둔다. 인자는 `-instanceName TashaPoseSDK -copyAppSettings . -copySessionUI . -noDefaultScene`이다.

저장소를 다시 받아도 개인 포즈와 원본 모델은 복원되지 않는다. `poses\`, 원본 Blender 파일과 텍스처는 별도 보관한다. Git 작업 폴더를 정리할 때 무시된 파일까지 일괄 삭제하지 않는다.

<a id="sources"></a>
## 수정할 곳 찾기

| 작업 | 원본 또는 진입점 |
| --- | --- |
| DAZ 시작·종료, 모델 연결, 카메라, 레이아웃 | [native/plugin.cpp](../native/plugin.cpp)의 `TashaPlugin` |
| 관절 매핑, 프리셋, 파일, 실행 취소 | 같은 파일의 `Rig`, `presets`, `run`과 [포즈 규격](pose.md) |
| 패널 배치, 입력, 그리기, 조절 범위 | [ui/panel.h](../ui/panel.h) · 두 실행 방식이 공유하는 Win32/GDI+ 패널 |
| SDK 상태 문구 | [native/panel_status.h](../native/panel_status.h) |
| DLL 빌드와 내보내기 | [native/build.ps1](../native/build.ps1), [native/plugin.def](../native/plugin.def) |
| 간편 화면 | [layout.ps1](../layout.ps1)이 DAZ의 `City Limits Lite.dsx`에서 `bridge\Studio.dsx`를 생성한다. 두 실행 방식이 공유한다. |
| 모델과 텍스처 | [모델 변환](#model) |
| 구형 실행기 | [TashaPose.cpp](../TashaPose.cpp) → [bridge/start.dsa](../bridge/start.dsa) → [bridge/pose.dsa](../bridge/pose.dsa). `runtime\` 아래 세션 파일로 통신한다. |

루트의 [build.ps1](../build.ps1)은 구형 EXE를 빌드하면서 공유 레이아웃도 다시 쓴다. [launch-test.ps1](../launch-test.ps1)은 스크립트 실험용이다. SDK 작업에는 아래의 `native\build.ps1`과 전용 인스턴스를 사용한다.

<a id="installed"></a>
## 설치본부터 확인

아래 명령은 DAZ를 열거나 닫지 않는다. 파일 해시는 디스크의 두 DLL이 같은지 보여준다. 이미 실행 중인 프로세스가 언제 어떤 경로에서 DLL을 읽었는지는 프로세스와 시작 로그로 따로 확인한다.

```powershell
Set-Location -LiteralPath 'V:\tools\daz-quick'
$installed = Join-Path $env:APPDATA 'DAZ 3D\Studio6\plugins\dsp_tasha_pose.dll'
Get-FileHash -LiteralPath '.\build\dsp_tasha_pose.dll', $installed -Algorithm SHA256 |
    Format-List Path, Hash
Get-CimInstance Win32_Process -Filter "Name='DAZStudio.exe'" | ForEach-Object {
    [pscustomobject]@{
        Id = $_.ProcessId
        Instance = [regex]::Match($_.CommandLine, '-instanceName\s+(\w+)').Groups[1].Value
        Plugin = ((Get-Process -Id $_.ProcessId).Modules |
            Where-Object ModuleName -eq 'dsp_tasha_pose.dll').FileName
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
Get-FileHash -LiteralPath '.\build\dsp_tasha_pose.dll' -Algorithm SHA256
```

MSVC가 C++17, `/MD`, `/O2`로 `plugin.cpp`와 SDK의 `dzsdkmemorydefines.cpp`를 컴파일한다. `dzcore`, `dzsdkmemory`와 Qt Core, Widgets, Gui, Xml을 연결한다. DLL에는 `getSDKVersion`과 `getPluginDefinition`을 내보낸다. 성공하면 `build\dsp_tasha_pose.dll`이 바뀐다. 설치본은 그대로다.

<a id="install"></a>
## 설치 교체와 복구

1. 설치 교체가 요청된 경우에만 진행한다. 위 조회로 DLL을 사용 중인 모든 창을 확인한다. 사용자 작업을 저장할 수 있게 하고 해당 프로세스가 종료될 때까지 기다린다. 강제로 끝내지 않는다.
2. 기존 설치 DLL과 해시를 플러그인 탐색 폴더 밖에 보관한다. 변경 전 소스와 짝을 맞춰 둔다. 새 빌드의 DLL 한 개만 `%APPDATA%\DAZ 3D\Studio6\plugins\dsp_tasha_pose.dll` 위치에 배치한다. DAZ의 Qt 런타임과 기존 바로가기는 유지한다.
3. 설치본과 빌드본의 SHA-256 일치를 확인한다. 새 실험 창에서 아래 절차로 검증한다. **실험 창도 공통 설치본을 읽는다.** 빌드 폴더의 DLL을 자동으로 시험하지 않는다.
4. 실패하면 실험 로그를 남기고 DLL을 사용하는 창이 안전하게 종료된 뒤 백업본을 원래 위치에 복원한다. 백업 해시와 재시작 로그를 확인한다. 레이아웃이나 모델까지 변경했다면 같은 시점의 파일을 함께 확인한다.

<a id="lab"></a>
## 실험용 실행과 확인

실험 창은 포즈와 인스턴스 설정을 분리한다. 코드, 모델과 `bridge\Studio.dsx`는 일반 SDK 창과 공유한다. 실험용 이름으로 이미 열린 창이 있으면 그 창의 상태부터 확인한다. 아래 명령은 사용자가 직접 조작할 새 DAZ 창을 연다.

```powershell
$homeDir = 'C:\Program Files\DAZ 3D\DAZStudio6'
Start-Process -FilePath (Join-Path $homeDir 'DAZStudio.exe') -WorkingDirectory $homeDir -ArgumentList '-instanceName TashaPoseSDKLab -copyAppSettings . -copySessionUI . -noDefaultScene' -PassThru
```

일반 SDK 바로가기는 위 인자에서 `TashaPoseSDKLab` 대신 `TashaPoseSDK`를 사용한다. Welcome이나 다른 모달 창은 닫아야 시작 처리가 이어진다.

| 변경 범위 | 실험 창에서 확인할 동작 | 기대 결과 |
| --- | --- | --- |
| 시작과 모델 | 빈 장면에서 시작 | 타샤 한 명, 편안 자세, 프리셋 4개와 조절값 12개가 보인다. |
| 자세와 저장 | 인사 → 머리 좌우 회전 37° → 저장 → 중립 → 되돌리기 | 37° 인사로 돌아온다. `test\native-poses\`에 시점별 파일과 `latest.pose`가 생긴다. |
| 불러오기 | 시선 → 불러오기 | [예시 값](pose.md)과 일치한다. 일반 `poses\`는 바뀌지 않는다. |
| 카메라와 화면 | 얼굴 보기 → 전신 보기 → DAZ 패널 두 번 | 구도와 도구 표시가 바뀌고 포즈가 유지된다. |
| 종료 처리 | 간편 화면에서 패널만 닫기 | 일반 레이아웃이 돌아오고 DAZ 창과 장면이 남는다. |

영향을 받는 행만 확인한다. 저장 검사는 실험 폴더의 최근 파일을 갱신한다. 재사용할 값은 미리 보관한다. 기록에는 검사한 DLL의 해시, 인스턴스, 조작 결과와 미확인 범위를 남긴다.

## 시작과 오류 진단

[플러그인](../native/plugin.cpp)은 시작·모달·장면 로딩이 끝날 때까지 기다린다. 장면에 노드가 하나라도 있으면 모델을 추가하지 않고 시작을 건너뛴다. 빈 장면에서는 `model\Library`를 매핑하고 `Tasha.duf`의 `Tasha` 뼈대를 연결한다. 일반 레이아웃을 인스턴스별 `tasha-standard.dsx`로 저장한 뒤 간편 화면과 편안 자세를 적용한다.

로그 경로에 대괄호가 있어 `-LiteralPath`를 쓴다. 아래는 실험용이다. 일반 SDK 기록은 폴더명에서 `Lab`을 뺀다.

```powershell
$log = Join-Path $env:APPDATA 'DAZ 3D\Studio6 [TashaPoseSDKLab]\log.txt'
Select-String -LiteralPath $log -Pattern 'Daz Studio .* starting|dsp_tasha_pose\.dll|TashaSDK:' |
    Select-Object -Last 20 -ExpandProperty Line
```

| 관찰 | 확인할 항목 |
| --- | --- |
| DLL 로드 메시지만 있고 `TashaSDK: startup`이 없음 | 최근 시작 시각, 인스턴스 이름과 바로가기 대상을 확인한다. |
| `startup` 후 멈춤 | Welcome, 모달 대화상자나 장면 로딩이 끝났는지 확인한다. |
| `startup skipped - occupied scene` | 기존 장면을 보존하고 빈 실험 창을 사용한다. 현재 창의 장면을 지워도 시작 절차가 자동으로 반복되지 않는다. |
| `missing model or rig` | 고정 루트, DUF와 그 하위 리소스, `Tasha` 노드 및 필수 뼈 이름을 대조한다. |
| `layout save failed` 또는 `panel creation failed` | 인스턴스 설정 폴더의 쓰기 가능 여부 또는 Win32 패널 생성 지점을 각각 확인한다. |
| `ready` 이후 조작이 반영되지 않음 | 모달 창과 모델 교체 여부를 확인한다. 기존 리그가 사라지면 자동으로 새 리그에 연결하지 않는다. 실험 창은 명령별 상태와 12개 값도 기록한다. |

`ready`는 패널 초기화 기록이다. 실제 구도와 레이아웃은 화면에서도 확인한다. CMS 연결, 계정 로그인과 SDK 로드는 서로 다른 상태다. [설치 이력](status.md)을 확인하고 플러그인 오류를 진단할 때 설치 관리자를 다시 실행하지 않는다.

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
