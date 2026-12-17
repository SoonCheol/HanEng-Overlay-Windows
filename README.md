# HanEng Overlay Windows

Windows 11용 한/영 입력 상태 표시기. 마우스 커서 옆에 원형 태극 또는 성조기를 표시합니다.

- 원본 태극 이미지 SHA-256 검증 및 기존 Android 앱과 동일한 무회전 크롭.
- 클릭을 통과시키는 비활성 투명 창, 커서 위치 8ms 타이머 목표, 이동할 때만 위치 갱신.
- 입력 언어는 포커스된 스레드의 HKL 및 Korean IME conversion mode 조회. 키 입력을 기록하거나 단순 반전하지 않습니다. 조회 실패 및 다른 언어는 숨김.
- 트레이 메뉴에서 크기, 위치, 투명도, 자동 시작, 자동 업데이트 설정.
- 툴팁 자동 회피(기본 켜짐): Win32 툴팁 창(`tooltips_class32` 등)의 화면 사각형과 아이콘 후보 위치가 겹치는지 검사하고, 겹치면 커서 주변의 다른 위치로 이동합니다. 툴팁이 사라지거나 기본 위치가 다시 비면 선택한 가까이/기본/멀게 위치로 돌아옵니다. 모든 후보가 가려지면 겹침을 피하기 위해 아이콘을 잠시 숨깁니다. 트레이 메뉴에서 끌 수 있습니다.
- 감지는 별도 최상위 툴팁 창을 대상으로 합니다. 브라우저·앱이 콘텐츠 내부에 직접 그리는 툴팁이나 별도 창 핸들을 노출하지 않는 사용자 지정 툴팁은 감지되지 않을 수 있습니다.
- 단일 x64 EXE, 정적 MSVC 런타임. 업데이트에는 Windows 기본 PowerShell 사용.
- 실행 시 GitHub Releases 최신 버전 확인. 사용자 동의 후 다운로드, SHA-256 비교, 기존 EXE 백업, 교체 및 재실행. 서명되지 않은 배포이므로 체크섬은 전송 무결성 검증이며 게시자 서명 검증은 아닙니다.
- 쓰기 가능한 로컬 폴더에 EXE를 보관하세요. 관리자 권한 없이 실행합니다.

## 빌드
GitHub Actions에서 Windows x64 빌드 및 release 배포. 버전은 0.1.x (Actions 실행 번호).
로컬: Python + Pillow, CMake, Visual Studio C++ x64 도구 설치 후
```powershell
python -m pip install Pillow==11.3.0
python tools/prepare_badges.py
cmake -S . -B build -A x64
cmake --build build --config Release
```

## 실기 검증 필요
Windows 11 26H2에서 메모장, Chrome, 탐색기, 관리자 앱, 새/이전 Microsoft IME, 앱 간 이동, 다중 모니터 DPI, 드래그 및 빠른 커서 이동, 자동 실행 및 실제 버전 간 업데이트를 확인해야 합니다. 일부 TSF 앱이나 높은 권한의 앱에서는 IME 상태 조회가 실패하거나 실제 상태와 다를 수 있습니다. 보안 데스크톱은 지원하지 않습니다. 성능 수치는 목표이지 측정값이 아닙니다.
