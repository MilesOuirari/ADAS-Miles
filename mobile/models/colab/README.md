# Training on Google Colab

`train.ipynb` trains the street networks on a graphics card and writes one result file. It is made for somebody who does not program:

**https://colab.research.google.com/github/MilesOuirari/ADAS-Miles/blob/android-app/mobile/models/colab/train.ipynb**

Trained are `facing`, `scene`, `users` and `scene_large`, in this order. `scene_large` is `scene` with the larger encoder YOLOX-m, only for
the large file of fast phones; it is worth its time on the phone only if it beats `scene` clearly at the same input (`mean_iou` in `facts.json`).

The networks, their losses, the choice of the samples, the export and the measurements are those of `../scene`, `../facing` and
`../users`. Input, output and file format stay the same, so the new files replace the old ones without a change in the app.

| Part | File | What it does |
|---|---|---|
| Course of the whole | `run.py` | checks, rehearsal with a few pictures, data, trainings in order, result; speaks to the user in plain sentences |
| Data | `prepare.py`, `list_a2d2.py`, `a2d2_files.json` | fetches A2D2 and comma10k beside the training and makes the small copy of `../streets`. The list holds the place of every single file, so 54 GB are loaded instead of 230 |
| | `panda.py`, `panda_files.json` | cut-outs of PandaSet, only if the user agrees to its terms |
| | `lights_by_eye.json` | arrows and wrong colours of traffic lights, seen by eye: numbers of the lights as `../streets/lights.py` counts them |
| Samples on the card | `pool.py`, `change.py` | see below |
| Training | `tasks.py`, `train.py`, `users_loss.py` | the networks as tasks for one loop |
| Storage | `keep.py` | states in the Drive that survive a stop at any moment; if the Drive is full, `train.py` keeps the state on the disk and goes on |
| Result | `finish.py`, `plain.py`, `before.txt` | ONNX files compared with the network, numbers on the drives held back, `result.zip` |
| More pictures | `data.ipynb`, `data.py` | loads pictures of the night, two-wheelers, traffic lights, bumps, holes and Tunisian roads into the owner's Drive, about 10 GB. `night.ipynb` trains with them. The night set (BDD100K) is not for commercial use |
| Training with them | `night.ipynb`, `night_run.py`, `night_data.py`, `night_marks.py`, `night_loss.py`, `night_tasks.py`, `night_measure.py` | see "Night, holes and bumps" |
| Command line | `key.ipynb` | makes a key for one hour, so that Google's `colab` tool on another computer can start the owner's card |
| Checks | `test_data.py` | `python test_data.py`, some seconds: stops, a lost source and a full Drive while pictures are loaded |
| | `test_night.py` | `python test_night.py`, some seconds: loss, views, labels, numbers and course of `night.ipynb` |
| | `test_colab.py` | `python test_colab.py`, some minutes, no data and no card needed |
| | `try_card.py` | every part for some seconds on a real card: does it work, how fast is it, how much memory is needed; about four minutes |

## Without the notebook

`run.py` needs neither the notebook nor a Drive, only a folder that survives a stop:

```
pip install onnx==1.24.0 onnxruntime==1.32.0
python try_card.py
nohup python -u run.py --work /content/miles --state /content/state --hours 3.5 > run.log 2>&1 &
python pieces.py cut /content/state /content/pieces
```

With `MILES_START=FOLDER` in front, a network begins with `FOLDER/<name>.pt` if that file exists (weights as the training scripts beside this
folder write them) instead of the weights of COCO, and learns in smaller steps. The drives held back must be the same ones.

Started again with the same folders, it goes on where it was. `pieces.py` cuts the newest states and finished networks into files of at
most 90 MB to carry them to another machine; `pieces.py join` puts them together there.

## Night, holes and bumps

**https://colab.research.google.com/github/MilesOuirari/ADAS-Miles/blob/android-app/mobile/models/colab/night.ipynb**

`night_run.py` copies the pictures of `data.py` from the Drive to the disk, rehearses, and trains two networks with the loop of `train.py`.
The result is `result_night.zip`. The networks are candidates: they come into the app only after the tests of the app on recorded drives.

| | `night` | `holes` |
|---|---|---|
| Network | the users network of the app (`../users`, start: YOLOX-s and `../users/branches.pt`), goes on learning as a whole; only its first layers stay | YOLOX-tiny with three kinds: pothole, manhole, speed bump. New, the app cannot use it yet |
| Pictures | BDD100K by night, at dusk and with two-wheelers (74 %), S2TLD traffic lights (12 %), Tunisian roads (14 %) | bumps set (60 %), RDD2022 without China (40 %) |
| Drawn more often | people, two-wheelers, cars seen from the side | speed bumps, manholes |
| Held back | the `val` part of BDD100K, the last tenth of S2TLD | the `test` parts |
| Loss | that of YOLOX (SimOTA), `night_loss.py` | the same |

- **Unlike before, boxes and scores of road users change.** `night.txt` therefore shows app and new network side by side, by day too, and also at the
  score where the new one is wrong as seldom as the old one.
- The sets of lights and of Tunisia have no marks of road users. YOLOX-x marks them (`night_marks.py`): from a score of 0.45 on as truth, between
  0.15 and 0.45 left open. What is found in an open box counts neither as right nor as wrong.
- Nobody has labelled directions here. The network has to answer as the one in the app does (loss "as before"), also for arrows of lights.
- In RDD2022 whole zebra crossings and manholes of the Chinese pictures are marked as potholes, so these are left out. Nobody marked manholes
  and bumps in that set: finding them there is not punished.
- The Tunisian pictures have no marks of holes. `tunisia_look.jpg` shows what the new network finds there, to be judged by eye.
- `night.pt` is made with BDD100K, which is **not for commercial use**: only for a free app. `holes.pt` has no such data.

### The same on Kaggle, without a browser

`kaggle/go.py` starts both steps with Kaggle's own tool, and a login for it, from any computer:

    python kaggle/go.py pictures --owner NAME     # without a card: loads the pictures; they stay in the private output of this run
    python kaggle/go.py train --owner NAME        # with a card: night_run.py with these pictures
    python kaggle/go.py state --owner NAME
    python kaggle/go.py fetch --owner NAME --to FOLDER

Both runs are private and have to stay so, because of the licences of the pictures. First run there: 1 January 2027.

## Two weak processor cores and a fast card

Preparing one picture for `scene` as in `../scene/scene_data.py` takes 30 ms of a processor core, reading it 6 ms (measured on a desktop
core), and a T4 wants 100 or more pictures a second (estimated). So pictures only get read and unpacked by the processor. They lie in a
stock on the card (about 1500 pictures of `scene`), threads
exchange the oldest ones all the time, and turning, scaling, light, weather, blur, noise and JPEG happen on the card for the whole
batch. If the processor is slow, a picture is used some more times, always in another view and light; the card never waits.
`test_colab.py` compares both ways: same picture for the same random numbers, same distribution over many.

All of A2D2 needs about 0.3 s of a processor core per picture (measured), so with two weak cores the data takes 50 to 90 minutes (estimated).
Meanwhile `scene` is trained with the drives that are there, then `scene_large`; also after a stop on a machine without data.
A drive that was missed because the connection was lost is tried again at the end; if it stays missing, the run says so and goes on.

## Stops

Every three minutes the whole state goes to the Drive: network, optimiser, running mean, random numbers, step and time used. Two files per
network are written in turn, so one good copy always exists and the bin of the Drive stays empty. The learning rate follows the share of
the time that is used up. Finished parts are skipped at the next start. The notebook fetches the newest program at every start; the
rehearsal is repeated only if the program, the card or PyTorch has changed. A state that no longer fits the network is not used.

A step with numbers that are not finite is left out and counted; if the memory is too small, the batch becomes smaller. If the Drive is
full, the user is told so, the state stays on the disk of the machine, and a finished network waits up to an hour for room.

## Drives that are never used

20181204_154421, 20181108_123750 and 20180925_135056 of A2D2 and ten drives of PandaSet are kept for the last examination. They are not in
the lists, so the notebook cannot load them. 20180810_142822 and 20181204_170238 are left out of the training and used for the numbers
in the result (for `facing` and `users` only the first one is held back).

## What the result file contains

`scene.pt`, `facing.pt`, `users.pt`, `scene_large.pt` (weights with 16 bits, to be loaded by the export scripts, `scene_large` with
`--size m`), the ONNX files of the first three in their usual size,
the output of the `measure_*.py` scripts, `facts.json` (versions, card, times, loss curves, commit) and `before.txt` (the same numbers of the
networks in the app). With PandaSet there is also `facing_panda`: to be used only if it is better than `facing` on the A2D2 drive held back.
**No pictures and no labels**: A2D2 (CC BY-ND) does not allow to pass on changed copies. For the same reason the packed data in the Drive is
private, and it is deleted when everything is finished.

## Data

A2D2: Audi Autonomous Driving Dataset, Audi AG 2020, CC BY-ND 4.0. comma10k: comma.ai, MIT. YOLOX start weights: Megvii, Apache 2.0.
PandaSet (optional): Hesai and Scale AI, CC BY 4.0 with additional terms.
