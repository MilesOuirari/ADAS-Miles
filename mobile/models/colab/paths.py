"""Makes the modules of the networks importable; they are used as they are."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.dirname(HERE)
for folder in ('streets', 'users', 'facing', 'scene'):
    if os.path.join(MODELS, folder) not in sys.path:
        sys.path.append(os.path.join(MODELS, folder))
