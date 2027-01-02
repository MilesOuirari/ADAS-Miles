# Road network

Reads lane lines, road edges, the vehicle ahead and the own movement from two camera pictures 0.2 s apart.
Used by `core/include/miles/road_net.hpp`. In the app it works only while Settings → "Camera only" is on: then it tells the own
speed and turns instead of GPS and motion sensors (`core/src/drive/eye_motion.hpp`), and lanes and vehicles are not taken from it. It is not trained by us and the weights are unchanged.

| | |
|---|---|
| From | [openpilot](https://github.com/commaai/openpilot), tag v0.11.0, `selfdrive/modeld/models/driving_vision.onnx` |
| SHA-256 | `ee29ee5bce84d1ce23e9ff381280de9b4e4d96d2934cd751740354884e112c66` |
| Licence | MIT, text below. The weights lie in the same repository, a separate licence for them is not mentioned there |
| Trained with | Drives of comma users. That data is not public |
| Size | 23 million weights, 0.8 billion multiplications per look |

The openpilot README says besides that its software is of alpha quality and for research purposes only, that it is not a
product, and that users hold Comma.ai harmless against claims which come from their use.

## Making the file

    python convert/road_net.py driving_vision.onnx road.onnx     # other notation, same numbers
    python convert/convert.py road.onnx road.tflite

Compared with the original on random input the results differ by less than 0.4, in outputs that reach 100.

## Input

Two views of the same picture, both 512 × 256, already turned so that they look straight along the road:
`img` with a focal length of 910 pixels, `big_img` with 455. Each holds six planes of the older picture and then six of
the newer one: gray at (even row, even column), (odd, even), (even, odd), (odd, odd), then U and V. Values 0 to 255.
What the camera does not see is filled with the edge of the picture. A picture less than about 1000 pixels wide costs
accuracy: at 480 pixels the distance of vehicles was wrong by 14 % instead of 3 %.

## Limits

- It guesses sizes from a usual height of the camera above the road. `RoadNet` corrects that with the real height.
- It does not know mouths of side roads, and behind parked cars it gives the kerb, not the space that is free.
- It names only one vehicle and does not say where in the picture it is.

## MIT licence

    Copyright (c) 2018, Comma.ai, Inc.

    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
    rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
    Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
    WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
    COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
    OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
