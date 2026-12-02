# MiniEngine-DynamicGI

[DirectX-Graphics-Samples](https://github.com/microsoft/DirectX-Graphics-Samples) 의 MiniEngine 에 Dynamic Global Illumination 을 구현하는 프로젝트.

## 준비

- Visual Studio 2022 (17.14 에서 확인), Desktop development with C++ workload, vcpkg 구성 요소
- Windows SDK
- inline raytracing (DXR Tier 1.1, Shader Model 6.5) 을 지원하는 GPU. WARP 는 지원하지 않는다.
- Python 3.12 와 [scripts/requirements.txt](scripts/requirements.txt) 의 package (`pip install -r scripts/requirements.txt`). `scripts/` 의 script 가 쓴다.
- VS Code 로 build 하고 실행하려면 C/C++ extension (`ms-vscode.cpptools`) 1.32.2 이상. Run Without Debugging 을 이 version 부터 지원한다. VS Code 의 build 는 `scripts/viewer.py` 로 하므로 Python 도 필요하다.

## 빌드와 실행

1. asset 을 받는다. ModelViewer 가 쓰는 Sponza (KhronosGroup glTF-Sample-Assets) 와 IBL texture (upstream DirectX-Graphics-Samples) 는 용량 때문에 repo 에 두지 않는다. Cornell box (Benedikt Bitterli 의 Mitsuba 3 scene) 도 받아 `scripts/cornellbox.py` 로 glTF 로 바꾼다. Amazon Lumberyard Bistro (NVIDIA ORCA) 는 받아서 `scripts/bistro.py` 로 Exterior 와 Interior 를 glTF 하나로 합친다. UE4 Sun Temple (NVIDIA ORCA) 은 받아서 `scripts/suntemple.py` 로 glTF 로 바꾼다. Living Room (Wig42 의 The Grey & White Room 을 [gltf-research-scenes](https://github.com/ErfanMo77/gltf-research-scenes) 가 glTF 로 바꾼 것) 은 받아서 `scripts/livingroom.py` 로 ModelViewer 가 읽을 수 있게 바꾼다. Bistro 와 Sun Temple 의 script 는 FBX 를 읽으려고 Blender 를 쓴다. Blender 는 `fetch-assets.ps1` 이 `Tools/Blender/` 에 받는다. 다른 Blender 를 쓰려면 환경 변수 `BLENDER` 에 `blender.exe` 의 경로를 둔다. scene 은 `MiniEngine/ModelViewer/Scenes/` 의 scene file 로 연다.

   ```powershell
   .\scripts\fetch-assets.ps1
   ```

2. `MiniEngine/MiniEngine.slnx` 를 열고 ModelViewer 를 build 후 실행한다. DirectXTex, DirectXMesh 는 첫 build 때 vcpkg 가 받는다.

   VS Code 에서는 repo root 를 열고 Visual Studio 와 같은 단축키를 쓴다.

   - Ctrl+Shift+B: Debug 를 build 한다. Profile 과 Release 는 Terminal > Run Task 의 `build Profile`, `build Release` 로 build 한다.
   - Ctrl+F5: Run and Debug 에서 고른 configuration 을 build 한 뒤 실행한다.
   - F5: Ctrl+F5 와 같고, debugger 를 붙여 실행한다.

조작법은 [MiniEngine/readme.md](MiniEngine/readme.md) 에 있다.

## 자동화 test 와 측정

[scripts/viewer.py](scripts/viewer.py) 는 ModelViewer 를 명령으로 띄우고 조작해 test 와 측정을 자동화한다. 쓰는 법은 [docs/harness.md](docs/harness.md) 에 있다.

## 프로젝트 정책

이 repo 에서 작업할 때 따르는 정책은 [docs/policy.md](docs/policy.md) 에 있다.

## License

| 대상 | License | 파일 |
| --- | --- | --- |
| 이 프로젝트의 작업 | MIT License | [LICENSE](LICENSE) |
| upstream MiniEngine 코드 | Microsoft 의 MIT License | [MiniEngine/License.txt](MiniEngine/License.txt) |
| 다른 project 에서 가져온 코드 | 출처 project 의 license | [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) |
| Sponza asset | Cryengine Limited License Agreement | `MiniEngine/ModelViewer/glTF-Sample-Assets/Models/Sponza/LICENSE.md` |
| Cornell box asset | CC0 1.0 | `MiniEngine/ModelViewer/Bitterli/cornell-box/LICENSE.txt` |
| Bistro asset (Amazon Lumberyard Bistro, Open Research Content Archive (ORCA), http://developer.nvidia.com/orca/amazon-lumberyard-bistro) | CC-BY 4.0 | `MiniEngine/ModelViewer/Bistro/Bistro_v5_2/LICENSE.txt` |
| Sun Temple asset (Unreal Engine Sun Temple, Open Research Content Archive (ORCA), http://developer.nvidia.com/orca/epic-games-sun-temple) | CC BY-NC-SA 4.0. 이 프로젝트는 수익을 목적으로 하지 않으므로 비상업 조건 안에서 쓴다. | `MiniEngine/ModelViewer/SunTemple/SunTemple_v4/SunTemple/LICENSE.txt` |
| Living Room asset ("The Grey & White Room" by Wig42, Benedikt Bitterli Rendering Resources, https://benedikt-bitterli.me/resources/. glTF 판은 https://github.com/ErfanMo77/gltf-research-scenes/tree/575161c31352adb0032801ac8d29d8169425ff60/scenes/living-room) | CC BY 3.0 (https://creativecommons.org/licenses/by/3.0/) | 받는 파일에 없다. 원본 repo 의 https://github.com/ErfanMo77/gltf-research-scenes/blob/575161c31352adb0032801ac8d29d8169425ff60/scenes/living-room/source/LICENSE.txt |

경로로 적은 asset 의 license 파일은 `scripts/fetch-assets.ps1` 로 asset 을 받은 뒤에 생긴다.
