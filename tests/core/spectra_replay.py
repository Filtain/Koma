"""Check mixed legacy/Spectra edits against isolated 0.4 optics, including cache hits."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np

from film_chart import ROOT, chart


def check(probe, shader, recipes):
    manifest = json.loads((recipes / 'manifest.json').read_text(encoding='utf-8'))
    stocks = {row['recipe_id']: row for row in manifest['recipes']}
    pairs = []
    for stock in ('gold200_vintage', 'portra400_documentary', 'ektar100_vivid', 'pro400h_airy'):
        row = stocks[stock]
        for role in ('default_calibration', 'auto_grade_calibration'):
            profile = row['variants'][row[role]]
            assert profile.startswith('ks04_' + stock + '_')
            pair = (profile[5:], profile)
            if pair not in pairs:
                pairs.append(pair)
    assert len(pairs) == 5
    data = chart()
    def run(folder, ids):
        args = [probe, shader, folder, '256', '256', '9', '9', *ids]
        raw = subprocess.check_output(args, input=data.tobytes())
        frames = np.frombuffer(raw, np.float32).reshape(len(ids), 2, *data.shape)
        assert np.isfinite(frames).all()
        return frames

    ids = [pair[0] for pair in pairs]
    original = run(recipes, ids)
    with tempfile.TemporaryDirectory(prefix='koma-optics-') as tmp:
        folder = Path(tmp)
        (folder / 'spectral_luts').mkdir()
        shutil.copyfile(recipes / 'ks04_papers_and_cmfs.json', folder / 'papers_and_cmfs.json')
        for old, new in pairs:
            meta = json.loads((recipes / (new + '.json')).read_text(encoding='utf-8'))
            meta['recipe_id'] = old
            (folder / (old + '.json')).write_text(json.dumps(meta), encoding='utf-8')
            shutil.copyfile(recipes / 'spectral_luts' / (new + '.lut3d'),
                            folder / 'spectral_luts' / (old + '.lut3d'))
        spectra = run(folder, ids)
    mixed = run(recipes, [name for pair in pairs for name in pair] * 2)
    for i, (old, new) in enumerate(pairs):
        assert not np.array_equal(original[i], spectra[i]), new
        for offset in (0, 2 * len(pairs)):
            assert np.array_equal(mixed[offset + 2*i], original[i]), old
            assert np.array_equal(mixed[offset + 2*i + 1], spectra[i]), new
    print('PASS mixed replay, 5 legacy and 5 Spectra profiles, scanner and RA-4, repeated twice')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probe', type=Path)
    parser.add_argument('--shader', type=Path, default=ROOT/'engine/shaders/metal/chromafilm_kernels.metal')
    parser.add_argument('--recipes', type=Path, default=ROOT/'assets/recipes/v1')
    args = parser.parse_args()
    check(args.probe.resolve(), args.shader, args.recipes)
