"""Runs on Kaggle without a graphics card: loads the pictures of ../data.py. They become the private output of this run."""
import os
import subprocess
import sys

ROOT = os.environ.get('MILES_KAGGLE', '/kaggle')             # another folder for trials
CODE = ROOT + '/tmp/code'
REPOSITORY = 'https://github.com/MilesOuirari/ADAS-Miles'


def program():
    """The newest version of the training programs."""
    if not os.path.exists(CODE):
        subprocess.run(['git', 'clone', '-q', '--depth', '1', '--branch', 'android-app', '--filter=blob:none', '--sparse', REPOSITORY, CODE], check=True)
        subprocess.run(['git', '-C', CODE, 'sparse-checkout', 'set', *(f'mobile/models/{n}' for n in ('colab', 'scene', 'facing', 'users', 'streets'))], check=True)
    return CODE + '/mobile/models/colab/'


def load(to, *more):
    """One set after the other: a source that fails does not stop the others."""
    os.makedirs(to, exist_ok=True)
    for name in ('night', 'lights', 'bumps', 'holes', 'tunisia'):
        subprocess.run([sys.executable, '-u', program() + 'data.py', '--to', to, '--work', ROOT + '/tmp/load', '--sets', name, *more], check=False)


if __name__ == '__main__':
    load(ROOT + '/working', *sys.argv[1:])
    print(sorted(os.listdir(ROOT + '/working')), flush=True)
    if not all(os.path.exists(f'{ROOT}/working/{n}-01.zip') for n in ('night', 'bumps', 'holes')):
        sys.exit('the most important pictures are missing')
