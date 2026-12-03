# MiniEngine-DynamicGI

[DirectX-Graphics-Samples](https://github.com/microsoft/DirectX-Graphics-Samples) 의 MiniEngine (DirectX 12) 에 bake 없는 실시간 Global Illumination 을 구현한 프로젝트. inline ray tracing 으로 간접광의 diffuse 반사와 specular 반사를 매 frame 구한다.

태양이 움직이면 간접광이 따라 바뀐다. **[▶ 데모 영상 (YouTube)](https://youtu.be/JPNvMXJsqBs)** 에서 Sponza 와 Sun Temple 을 차례로 볼 수 있다.

| Sponza | Sun Temple |
| --- | --- |
| [![Sponza](docs/images/readme/sponza.jpg)](https://youtu.be/JPNvMXJsqBs) | [![Sun Temple](docs/images/readme/sun-temple.jpg)](https://youtu.be/JPNvMXJsqBs) |

## 목표

MiniEngine 의 lighting 은 광원의 직접광과 Image Based Lighting (IBL) 으로 이루어져 있었다. 직접광이 비추지 않는 곳은 IBL 환경광으로만 밝아지므로, 조명이 바뀌어도 그곳의 밝기는 변하지 않는다.

이 프로젝트는 표면에서 튕겨 나온 간접광까지 계산해서 직접광이 비추지 않는 영역을 처리한다.

- 간접광의 diffuse 반사와 specular 반사를 모두 구한다.
- bake 없이 실시간으로 구하므로 조명과 scene 이 바뀌면 간접광도 따라 바뀐다.

| 직접광만 | + Diffuse GI | + Specular GI |
| --- | --- | --- |
| ![직접광만](docs/images/readme/direct-only.jpg) | ![Diffuse GI](docs/images/readme/diffuse-gi.jpg) | ![Specular GI](docs/images/readme/specular-gi.jpg) |

## 구현

### Path Tracer

Dynamic GI 가 맞는지 판단하려고 정답 image 를 만드는 path tracer 를 먼저 만들었다. path tracer 는 pixel 마다 ray 를 쏘고, ray 는 매번 다른 경로로 튕긴다. 매 frame 결과를 누적해 평균한다.

path tracing 은 rendering 방정식을 Monte Carlo 적분으로 푼다. 평균의 기댓값이 적분의 해와 같으므로 sample 을 쌓을수록 정답에 수렴한다.

path tracer, Dynamic GI, raster 의 opaque shading 은 모두 같은 glTF 2.0 metallic-roughness BRDF 를 쓴다. 세 결과의 차이가 BRDF 의 차이에서 오지 않게 하려는 것이다.

<img src="docs/images/readme/brdf-sharing.png" alt="세 renderer 가 같은 BRDF 를 쓴다" width="600">

### 기법 선택

| 기법 | 동적 scene 과 조명 | 화면 밖 간접광 | 다중 반사 |
| --- | :---: | :---: | :---: |
| Baked Lightmap | X | O | O |
| SSGI (Screen Space GI) | O | X | △ |
| LPV (Light Propagation Volumes) | O | O | X |
| VXGI (Voxel Cone Tracing) | O | O | △ |
| **DDGI (Ray-Traced Irradiance Probes)** | **O** | **O** | **O** |
| Lumen (UE5) | O | O | O |

동적 조명, 화면 밖 간접광, 다중 반사를 모두 다루는 ray traced probe 방식으로 diffuse GI 를 구현했다.

### Diffuse GI

일정 간격으로 놓은 probe 가 전 방향으로 ray 를 쏴서 자기 위치로 오는 간접광을 구한다. 표면을 shading 할 때는 주변 probe 에서 간접광을 읽어 보간한다.

1. **Probe Trace**: probe 마다 ray 를 쏘고, ray 가 맞은 표면을 직접광과 이전 frame 의 probe 간접광으로 shading 한다. 그래서 frame 이 지날수록 반사가 여러 번 쌓인다.
2. **Probe Update**: ray 의 결과를 probe 마다 8x8 irradiance texture 와 distance texture 에 누적한다.
3. **Interpolation**: 화면의 pixel 마다 주변 probe 8개의 irradiance 를 가중 평균한다.

| Probe 의 ray | Indirect Irradiance View |
| --- | --- |
| ![Probe 의 ray](docs/images/readme/probe-rays.jpg) | ![Indirect Irradiance](docs/images/readme/indirect-irradiance.jpg) |

#### Probe Visibility

벽 너머의 probe 도 보간에 들어가면 빛과 그림자가 벽을 넘어 샌다 (light leaking, shadow leaking). probe 의 가중치를 두 가지로 줄인다.

- **Chebyshev weight**: distance texture 는 probe 가 쏜 ray 의 거리를 방향별로 저장한다. 표면이 저장된 평균 거리보다 멀수록 probe 의 가중치를 줄인다.
- **Facing weight**: 표면의 normal 반대쪽에 있는 probe 의 가중치를 줄인다.

| Chebyshev weight | Facing weight |
| --- | --- |
| ![Chebyshev weight](docs/images/readme/chebyshev-weight.png) | ![Facing weight](docs/images/readme/facing-weight.png) |

| 적용 전 | 적용 후 |
| --- | --- |
| ![Visibility 적용 전](docs/images/readme/visibility-off.jpg) | ![Visibility 적용 후](docs/images/readme/visibility-on.jpg) |

#### Probe Relocation

mesh 안에 놓인 probe 는 비활성화되고, 비활성화된 probe 주변에 부자연스러운 경계가 생긴다. mesh 안의 probe 를 밖으로 나가는 방향으로 밀어낸다. 뒷면에 맞는 ray 의 비율이 높은 probe 는 보간에서 뺀다 (Probe Classification).

| Relocation Off | Relocation On |
| --- | --- |
| ![Relocation Off](docs/images/readme/relocation-off.jpg) | ![Relocation On](docs/images/readme/relocation-on.jpg) |

#### Importance Sampling

scene 이 바뀌지 않아도 간접광의 밝기가 흔들린다. probe 의 ray 몇 개만 밝은 표면에 맞으면 그 update 에서 밝기가 튀기 때문이다.

probe 마다 방향별 밝기 분포를 16x16 Guide Map 에 저장하고, guided ray 를 Guide Map 의 분포에 따라 밝은 방향에 더 많이 쏜다. probe 하나는 guided ray 128개와 uniform ray 128개를 쏜다. emissive 표면이 광원인 scene 을 위해 emissive triangle 위의 점으로 쏘는 ray 도 따로 둔다.

아래는 probe 하나가 쏜 ray 다. 청록색 uniform ray 는 모든 방향으로 고르게 퍼지고, 주황색 guided ray 는 햇빛이 드는 밝은 방향으로 몰린다.

<img src="docs/images/readme/guided-ray-lines.jpg" alt="probe 하나의 uniform ray 와 guided ray" width="480">

Cornell box 에서 pixel 마다 frame 간 간접광 휘도의 상대 표준편차를 칠한 noise map 이다. ray 수가 같아도 guided ray 를 쓰면 흔들림의 평균이 0.0360 에서 0.0154 로 약 57% 줄어든다 ([측정 기록](docs/guided-ray-measurements.md)).

<img src="docs/images/readme/guided-rays-noise.png" alt="guided ray 유무의 noise map" width="600">

### Specular GI

probe 는 방향별 irradiance 만 저장하므로 view 에 따라 바뀌는 반사를 표현할 수 없다. pixel 마다 반사 방향 주변으로 ray 를 쏴서 그 방향에서 오는 간접광을 구한다. ray 가 맞은 표면은 직접광과 probe 의 diffuse 간접광으로 shading 한다. screen space 가 아니라 ray tracing 이므로 화면 밖의 물체도 반사된다.

#### Roughness Probe Fallback

roughness 가 높을수록 반사 방향이 넓게 퍼지므로 pixel 마다 ray 1개로는 noise 가 크다.

- roughness 0.4 이하: ray 로만 구한다.
- roughness 0.6 이상: ray 를 쏘지 않고 probe 의 irradiance 로 근사한다.
- 그 사이: 두 값을 smoothstep 으로 섞는다.

| Path Tracer 4096 spp | Roughness Probe Fallback |
| --- | --- |
| ![Path Tracer](docs/images/readme/roughness-path-tracer.jpg) | ![Roughness Probe Fallback](docs/images/readme/roughness-fallback.jpg) |

#### Denoise

pixel 마다 frame 당 ray 1개만 쏘므로 부족한 sample 을 이웃 pixel 과 이전 frame 에서 보충한다.

- **Neighbor Reuse**: 이웃 pixel 의 반사 ray 결과를 현재 pixel 의 BRDF 로 평가해 재사용한다 (ratio estimator).
- **Temporal Accumulation**: 현재 pixel 이 이전 frame 에 있던 위치의 specular 에 누적해 평균한다. 이전 frame 들보다 크게 밝은 frame 은 상한을 둔다.
- 누적한 결과를 같은 surface 의 이웃 pixel 과 à-trous filter 로 평균한다.

| Specular GI Off | Denoise Off |
| --- | --- |
| ![Specular GI Off](docs/images/readme/specular-off.jpg) | ![Denoise Off](docs/images/readme/specular-no-denoise.jpg) |
| **Neighbor Reuse** | **Neighbor Reuse + Temporal Accumulation** |
| ![Neighbor Reuse](docs/images/readme/specular-neighbor-reuse.jpg) | ![Temporal Accumulation](docs/images/readme/specular-temporal.jpg) |

### 공통

- **Ray Cone**: ray 가 맞은 표면의 texture mip 을 ray cone 의 폭으로 고른다. 먼 표면일수록 낮은 해상도의 mip 을 읽는다.
- **Ray Traced Shadow**: directional light 의 그림자를 ray 로 구할 수 있다. probe ray 와 specular ray 가 맞은 표면의 그림자도 ray 로 구한다.
- **Dynamic GI Volume**: probe 를 둘 범위와 probe 간격을 scene 에 배치하는 volume 으로 정한다. scene 하나에 volume 을 여러 개 둘 수 있다.
- **조명**: directional, point, spot light 를 지원한다. Sun Path 는 directional light 를 태양 궤적으로 움직인다.

<img src="docs/images/readme/ray-cone.png" alt="Ray Cone" width="450">

## 성능

NVIDIA GeForce RTX 4060 Laptop GPU, 1920x1080 에서 잰 Dynamic GI 의 GPU 시간이다.

![Dynamic GI 의 GPU 시간](docs/images/readme/performance.png)

| scene | probe | Dynamic GI 의 GPU 시간 | FPS |
| --- | ---: | ---: | ---: |
| Sponza | 3420개 | 7.85 ms | 약 77 |
| Sun Temple | 2049개 (volume 6개) | 12.65 ms | 약 59 |

## 한계

- 반투명 mesh
- 움직이는 object 와 mesh
- 넓은 map
- GPU 시간
- 까다로운 probe 배치

## Debug 도구

GI 의 문제를 찾으려고 ModelViewer 에 debug 도구를 넣었다.

- probe sphere: probe 의 위치, irradiance, Classification 결과를 scene 에 그린다.
- ray sample line: 선택한 probe 의 ray 를 맞은 지점까지 그린다. 색은 ray 의 종류나 기여도로 고른다.
- Texture Viewer: probe 의 irradiance, distance, Guide Map 같은 texture 를 보여 준다. 고른 texel 이 가리키는 ray 를 scene 에서 강조한다.
- Inspect Pixel: pixel 하나에 probe 마다 들어간 가중치를 보여 준다.
- Dynamic GI Profiler: Dynamic GI 의 pass 마다 GPU 시간을 보여 준다.

## Scene

`MiniEngine/ModelViewer/Scenes/` 의 scene file 로 연다.

| scene file | 내용 |
| --- | --- |
| `Sponza.ini` | Sponza (KhronosGroup glTF-Sample-Assets) |
| `SunTemple.ini`, `SunTemple-Volumes.ini` | UE4 Sun Temple. `SunTemple-Volumes.ini` 는 실내를 Dynamic GI Volume 6개로 덮는다. |
| `Bistro-Day.ini`, `Bistro-Night.ini` | Amazon Lumberyard Bistro 의 낮과 밤 |
| `LivingRoom.ini` | The Grey & White Room |
| `CornellBox.ini` | Cornell box |

## 개발 기록

- 주간 발표 자료: [WEEK 1](docs/펄어비스%20인턴%20WEEK%201.pdf), [WEEK 2](docs/펄어비스%20인턴%20WEEK%202.pdf), [WEEK 3](docs/펄어비스%20인턴%20WEEK%203.pdf), [WEEK 5](docs/펄어비스%20인턴%20WEEK%205.pdf), [WEEK 6](docs/펄어비스%20인턴%20WEEK%206.pdf), [WEEK 7](docs/펄어비스%20인턴%20WEEK%207.pdf), [WEEK 8 (최종)](docs/펄어비스%20인턴%20WEEK%208.pdf)
- 측정 기록: [Probe visibility](docs/probe-visibility-measurements.md), [Emissive sampling](docs/emissive-sampling-measurements.md)

## 참고 자료

- Majercik et al., *Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields*, JCGT 2019
- Wright et al., *Lumen: Real-time Global Illumination in Unreal Engine 5*, SIGGRAPH 2022
- Stachowiak, *Stochastic Screen-Space Reflections*, SIGGRAPH 2015
- Schied et al., *Spatiotemporal Variance-Guided Filtering*, HPG 2017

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
