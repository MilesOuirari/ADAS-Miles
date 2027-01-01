"""Starts the runs on Kaggle from another computer, looks after them and fetches the result. Needs Kaggle's tool (pip install kaggle) and a login for it.

usage: go.py pictures|train|state|fetch --owner NAME_ON_KAGGLE [--to FOLDER] [--dry]
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TITLE = dict(pictures='Miles pictures', train='Miles training')
CARD = 'NvidiaTeslaT4'


def slug(job):
    return TITLE[job].lower().replace(' ', '-')


def metadata(job, owner):
    """Both runs are private: the night pictures must not be passed on."""
    card = job == 'train'
    return dict(id=f'{owner}/{slug(job)}', title=TITLE[job], code_file=job + '.py', language='python', kernel_type='script', is_private=True,
                enable_gpu=card, enable_internet=True, **(dict(machine_shape=CARD) if card else {}),
                dataset_sources=[], competition_sources=[], model_sources=[], kernel_sources=[f'{owner}/{slug("pictures")}'] if card else [])


def kaggle(*args):
    tool = shutil.which('kaggle', path=os.path.dirname(sys.executable) + os.pathsep + os.environ.get('PATH', ''))
    return subprocess.run([tool or 'kaggle', 'kernels', *args]).returncode


def main():
    p = argparse.ArgumentParser()
    p.add_argument('what', choices=('pictures', 'train', 'state', 'fetch'))
    p.add_argument('--owner', required=True)
    p.add_argument('--to', default='.')
    p.add_argument('--dry', action='store_true', help='only shows what would be sent')
    a = p.parse_args()
    if a.what == 'state':
        return max(kaggle('status', f'{a.owner}/{slug(job)}') for job in TITLE)
    if a.what == 'fetch':
        return kaggle('output', f'{a.owner}/{slug("train")}', '-p', a.to, '-o', '--file-pattern', r'(result_night\.zip|problem_night\.txt|tunisia_look\.jpg)$')
    with tempfile.TemporaryDirectory() as folder:
        shutil.copy(f'{HERE}/{a.what}.py', folder)
        with open(folder + '/kernel-metadata.json', 'w') as f:
            json.dump(metadata(a.what, a.owner), f, indent=1)
        if a.dry:
            print(open(folder + '/kernel-metadata.json').read())
            return 0
        return kaggle('push', '-p', folder, *(['--accelerator', CARD] if a.what == 'train' else []))


if __name__ == '__main__':
    sys.exit(main())
