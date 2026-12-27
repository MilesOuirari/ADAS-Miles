"""Users network: YOLOX as published, plus what it does not tell: direction and size of road users, state of lights.

The published part is never changed by the training. Boxes, kinds and scores of road users are therefore the same
numbers as those of the original YOLOX, and only the new branches can be wrong in a new way.
"""
import torch
import torch.nn as nn

from yolox import SIZES, Conv, Yolox

# COCO classes that matter on the road, in the order of the output channels.
KINDS = dict(person=0, bicycle=1, car=2, motorcycle=3, bus=5, train=6, truck=7, light=9)
COLOURS = ('red', 'red_yellow', 'yellow', 'green', 'off')
ARROWS = ('left', 'none', 'right')
# Directions in equal steps, clockwise, the first one centred on "away from us". Two answers are possible for many a
# vehicle, front or rear: a single vector would answer with their middle, which is always wrong.
BINS = 16
# Middle of the logarithm of length, width, height over all kinds: the network gives the difference.
MEAN_SIZE = (4.4, 1.9, 1.6)


class UsersNet(nn.Module):
    def __init__(self, size='s', width=96):
        super().__init__()
        c = SIZES[size][1]
        self.base = Yolox(size)
        for p in self.base.parameters():
            p.requires_grad_(False)
        # Direction and size, for every cell of the three fields: raw numbers of the directions, 3 x log size.
        self.facing = nn.ModuleList([nn.Sequential(Conv(int(k * c), width, 1), Conv(width, width, 3), Conv(width, width, 3),
                                                   nn.Conv2d(width, BINS + 3, 1)) for k in (256, 512, 1024)])
        # Lights are small: only the finest field, with a view of the still finer layer for their colour.
        self.near = Conv(int(128 * c), 48, 3, 2)
        self.wide = Conv(int(256 * c), 64, 1)
        self.light = nn.Sequential(Conv(112, width, 3), Conv(width, width, 3))
        self.light_box = nn.Conv2d(width, 4, 1)
        self.light_score = nn.Conv2d(width, 1 + len(COLOURS) + len(ARROWS), 1)
        nn.init.constant_(self.light_score.bias[:1], -5.0)
        self.kinds = list(KINDS.values())

    def train(self, mode=True):
        super().train(mode)
        self.base.eval()                                      # its statistics stay those of COCO
        return self

    def features(self, x):
        """Everything that is fixed: second layer, three fields of features."""
        net = self.base.backbone
        kept = {}
        hook = net.backbone.dark2.register_forward_hook(lambda m, i, o: kept.update(d2=o))
        fields = net(x)
        hook.remove()
        return kept['d2'], fields

    def published(self, fields):
        """[(box [N, 4, H, W], logits of object and kinds [N, 9, H, W])] for the steps 8, 16, 32."""
        out, h = [], self.base.head
        for k, x in enumerate(fields):
            x = h.stems[k](x)
            r, c = h.reg_convs[k](x), h.cls_convs[k](x)
            w, b = h.cls_preds[k].weight[self.kinds], h.cls_preds[k].bias[self.kinds]
            out.append((h.reg_preds[k](r), torch.cat((h.obj_preds[k](r), nn.functional.conv2d(c, w, b)), 1)))
        return out

    def added(self, d2, fields):
        y = self.light(torch.cat((self.wide(fields[0]), self.near(d2)), 1))
        return [f(x) for f, x in zip(self.facing, fields)], self.light_box(y), self.light_score(y)

    def forward(self, x):
        d2, fields = self.features(x)
        found = self.published(fields)
        facing, light_box, light_score = self.added(d2, fields)
        return (*[b for b, _ in found], *[s for _, s in found], *facing, light_box, light_score)


OUTPUTS = ('box8', 'box16', 'box32', 'score8', 'score16', 'score32', 'face8', 'face16', 'face32', 'light_box', 'light_score')
