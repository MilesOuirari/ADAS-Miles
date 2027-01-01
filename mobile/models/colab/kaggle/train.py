"""Runs on Kaggle with a graphics card: ../night_run.py with the pictures that pictures.py has loaded. The output is result_night.zip."""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.environ.get('MILES_KAGGLE', '/kaggle')             # another folder for trials
CODE = ROOT + '/tmp/code'
REPOSITORY = 'https://github.com/MilesOuirari/ADAS-Miles'
HOURS = '5'


def main():
    subprocess.run(['git', 'clone', '-q', '--depth', '1', '--branch', 'android-app', '--filter=blob:none', '--sparse', REPOSITORY, CODE], check=True)
    subprocess.run(['git', '-C', CODE, 'sparse-checkout', 'set', *(f'mobile/models/{n}' for n in ('colab', 'scene', 'facing', 'users', 'streets'))], check=True)
    there = glob.glob(ROOT + '/input/**/night-01.zip', recursive=True)
    if not there:
        sys.exit('the pictures are not attached; run pictures.py first')
    state = ROOT + '/tmp/state'
    for old in glob.glob(ROOT + '/input/**/state_of_training', recursive=True)[:1]:      # a run before this one that did not get to its end
        shutil.copytree(old, state, dirs_exist_ok=True)
    r = subprocess.run([sys.executable, '-u', CODE + '/mobile/models/colab/night_run.py', '--pictures', os.path.dirname(there[0]), '--work', ROOT + '/tmp/miles',
                        '--state', state, '--hours', HOURS, *sys.argv[1:]])
    for name in ('result_night.zip', 'problem_night.txt', 'tunisia_look.jpg'):
        if os.path.exists(f'{state}/{name}'):
            shutil.copy(f'{state}/{name}', ROOT + '/working/')
    if r.returncode:
        shutil.copytree(state, ROOT + '/working/state_of_training', dirs_exist_ok=True)
    sys.exit(r.returncode)


if __name__ == '__main__':
    main()
