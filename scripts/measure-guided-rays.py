import argparse
import sys
import time
from pathlib import Path

import matplotlib
import numpy as np

matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib import font_manager

sys.path.insert(0, str(Path(__file__).resolve().parent))
from imagefiles import read_dds_rgba32f
from measurementrecord import append_record_row, code_version, describe_machine
from viewer import REPO_ROOT, HarnessError, Session, baseline_scene, capture, start_instance, stop_instance

RECORD = REPO_ROOT / 'docs' / 'guided-ray-measurements.md'
RECORD_SECTION = '## Guided ray 와 간접광의 frame 간 흔들림'
IMAGE = REPO_ROOT / 'docs' / 'images' / 'readme' / 'guided-rays-noise.png'

SCENE = baseline_scene('CornellBox.ini')
DEBUG_SECTION = 'Dynamic GI Debug'
VOLUME = 'Dynamic GI Volume'
BASE_DEBUG = {'Indirect': 'Probe', 'Pause Updates': 0, 'Show Probes': 0}

RAY_SPLITS = (
    {'label': 'uniform 256', 'Rays per Probe': 256, 'Guided Rays per Probe': 0},
    {'label': 'guided 128 + uniform 128', 'Rays per Probe': 128, 'Guided Rays per Probe': 128},
)

CONVERGENCE_UPDATES = 300
CAPTURES = 32
LIT_LUMINANCE_SHARE = 0.01
WAIT_TIMEOUT = 600

LUMINANCE_WEIGHTS = np.array([0.2126, 0.7152, 0.0722])
FONT = 'C:/Windows/Fonts/malgun.ttf'


def assignments(settings):
    return '; '.join(f'{key}={value}' for key, value in settings.items())


def set_debug(session, settings):
    session.ask_ok(f'settings set {DEBUG_SECTION}: ' + assignments(settings))


def set_volume(session, settings):
    session.ask_ok(f'editor set {VOLUME}: ' + assignments(settings))


def probe_updates(session):
    return session.ask_ok('state gi')['state']['gi']['probe']['updates']


def probe_count(session):
    return session.ask_ok('state gi')['state']['gi']['probe']['probe_count']


def wait_for_updates(session, updates):
    target = probe_updates(session) + updates
    while (remaining := target - probe_updates(session)) > 0:
        session.ask_ok(f'frames {remaining}', timeout=WAIT_TIMEOUT)


def luminance_of_capture(session, name):
    path = capture(session, 'scene', name)
    luminance = read_dds_rgba32f(path)[..., :3] @ LUMINANCE_WEIGHTS
    path.unlink()
    return luminance


def temporal_noise_map(session, name):
    """pixel 마다 capture 사이 휘도의 표준편차를 평균 휘도로 나눈 map 과 평균 휘도."""
    total = None
    total_squares = None
    for index in range(CAPTURES):
        luminance = luminance_of_capture(session, f'{name}-{index:02d}').astype(np.float64)
        total = luminance if total is None else total + luminance
        total_squares = luminance ** 2 if total_squares is None else total_squares + luminance ** 2
    mean = total / CAPTURES
    deviation = np.sqrt(np.maximum(total_squares / CAPTURES - mean ** 2, 0.0))
    return np.divide(deviation, mean, out=np.zeros_like(mean), where=mean > 0), mean


def measure_split(session, split):
    set_volume(session, {key: split[key] for key in ('Rays per Probe', 'Guided Rays per Probe')})
    wait_for_updates(session, CONVERGENCE_UPDATES)
    name = f'r{split["Rays per Probe"]}-g{split["Guided Rays per Probe"]}'
    return temporal_noise_map(session, name)


def lit_mask(mean_luminance):
    return mean_luminance > LIT_LUMINANCE_SHARE * np.percentile(mean_luminance, 99)


def summarize(noise, mask):
    return {'mean': float(noise[mask].mean()), 'p90': float(np.percentile(noise[mask], 90))}


def format_row(today, code, machine, probes, split, summary):
    return [today, code, *machine, str(probes), str(split['Rays per Probe']), str(split['Guided Rays per Probe']), str(CAPTURES),
            f'{summary["mean"]:.4f}', f'{summary["p90"]:.4f}']


def lit_bounds(mask):
    rows = np.flatnonzero(mask.any(axis=1))
    columns = np.flatnonzero(mask.any(axis=0))
    return slice(rows[0], rows[-1] + 1), slice(columns[0], columns[-1] + 1)


def draw_noise_maps(maps, mask, summaries):
    font_manager.fontManager.addfont(FONT)
    plt.rcParams['font.family'] = font_manager.FontProperties(fname=FONT).get_name()
    color_max = float(np.percentile(maps[0][mask], 99))
    bounds = lit_bounds(mask)
    lit = mask[bounds]
    panel_width = 6.0
    panel_height = panel_width * lit.shape[0] / lit.shape[1]
    figure, axes = plt.subplots(1, len(maps), figsize=(panel_width * len(maps) + 1.2, panel_height + 0.9), dpi=150,
                                layout='constrained')
    for axis, split, noise, summary in zip(axes, RAY_SPLITS, maps, summaries):
        shown = np.where(lit, noise[bounds], np.nan)
        image = axis.imshow(shown, cmap='magma', vmin=0.0, vmax=color_max)
        axis.set_title(f'{split["label"]}  (평균 {summary["mean"]:.4f})', fontsize=15)
        axis.axis('off')
    colorbar = figure.colorbar(image, ax=axes, shrink=0.9, pad=0.01)
    colorbar.set_label('frame 간 휘도의 상대 표준편차', fontsize=13)
    IMAGE.parent.mkdir(parents=True, exist_ok=True)
    figure.savefig(IMAGE, bbox_inches='tight', facecolor='white')
    plt.close(figure)


def measure(args):
    code = code_version()
    today = time.strftime('%Y-%m-%d')
    instance = start_instance('Profile', scene=SCENE, build_first=not args.no_build)
    rows = []
    maps = []
    means = []
    try:
        session = Session(instance)
        try:
            session.ask_ok('ui hide')
            set_debug(session, BASE_DEBUG)
            machine = describe_machine(session)
            probes = probe_count(session)
            print(', '.join(machine), flush=True)
            for split in RAY_SPLITS:
                noise, mean = measure_split(session, split)
                maps.append(noise)
                means.append(mean)
        finally:
            session.close()
    finally:
        stopped = stop_instance(instance)
    print(f'{stopped["result"]}, exit reason={stopped["exit_reason"]}')
    if stopped['exit_reason'] != 'normal':
        return 1

    mask = lit_mask(means[0])
    summaries = [summarize(noise, mask) for noise in maps]
    for split, summary in zip(RAY_SPLITS, summaries):
        row = format_row(today, code, machine, probes, split, summary)
        print(' | '.join(row[5:]), flush=True)
        rows.append(row)
    if args.record:
        for row in rows:
            append_record_row(RECORD, RECORD_SECTION, row)
        draw_noise_maps(maps, mask, summaries)
        print(f'recorded in {RECORD}, drew {IMAGE}')
    return 0


def main():
    parser = argparse.ArgumentParser(description=f'measure how much the indirect light flickers between frames with and without guided rays against {RECORD.name}')
    parser.add_argument('--no-build', action='store_true', help='use the exe as it is')
    parser.add_argument('--record', action='store_true', help=f'append the measured rows to {RECORD.name} and draw {IMAGE.name}')
    args = parser.parse_args()
    try:
        return measure(args)
    except HarnessError as error:
        print(f'error: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
