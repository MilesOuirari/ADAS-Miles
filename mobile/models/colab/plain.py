"""Runs a script of the networks with 32 bit numbers instead of bfloat16, which many processors of Colab cannot do in hardware.

usage: plain.py SCRIPT ARGUMENTS...
"""
import contextlib
import os
import runpy
import sys

import torch

if __name__ == '__main__':
    torch.autocast = lambda *_, **__: contextlib.nullcontext()
    sys.argv = sys.argv[1:]
    sys.path[0] = os.path.dirname(os.path.abspath(sys.argv[0]))
    runpy.run_path(sys.argv[0], run_name='__main__')
