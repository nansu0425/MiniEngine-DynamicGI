# Guided ray 측정 기록

Guided ray 작업이 잰 값 중 다시 재면 바뀌거나 다시 재기 비싼 것을, 잰 조건과 함께 남긴다.

- 항목은 그 값을 잰 script 가 덧붙인다. 덧붙이기만 하고, 고치거나 지우지 않는다.
- 코드 열은 잴 때의 HEAD 다. `+` 는 commit 하지 않은 변경이 있었다는 뜻이다.

## Guided ray 와 간접광의 frame 간 흔들림

`python scripts/measure-guided-rays.py --record` 가 덧붙인다. 표에 없는 조건은 그 script 가 정한다.

- rays 는 Rays per Probe (uniform ray 수), guided 는 Guided Rays per Probe 다.
- 상대 표준편차는 pixel 마다 capture 사이 휘도의 표준편차를 그 pixel 의 평균 휘도로 나눈 값이다. 평균과 p90 은 빛이 닿는 pixel 만으로 낸다.
- noise map 은 `--record` 가 `images/readme/guided-rays-noise.png` 에 그린다.

![Guided ray 유무의 noise map](images/readme/guided-rays-noise.png)

| 날짜 | 코드 | config | GPU | scene | Probes | rays | guided | capture | 상대 표준편차 평균 | 상대 표준편차 p90 |
|---|---|---|---|---|---|---|---|---|---|---|
| 2026-12-03 | 630b0d9+ | Profile | NVIDIA GeForce RTX 4060 Laptop GPU | 1920x1080 | 1024 | 256 | 0 | 32 | 0.0365 | 0.0744 |
| 2026-12-03 | 630b0d9+ | Profile | NVIDIA GeForce RTX 4060 Laptop GPU | 1920x1080 | 1024 | 128 | 128 | 32 | 0.0154 | 0.0260 |
| 2026-12-03 | 1a36dfd+ | Profile | NVIDIA GeForce RTX 4060 Laptop GPU | 1920x1080 | 1024 | 256 | 0 | 32 | 0.0360 | 0.0737 |
| 2026-12-03 | 1a36dfd+ | Profile | NVIDIA GeForce RTX 4060 Laptop GPU | 1920x1080 | 1024 | 128 | 128 | 32 | 0.0154 | 0.0261 |
