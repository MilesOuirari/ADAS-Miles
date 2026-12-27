"""Several training processes on one busy computer: each trains alone, now and then they take the mean of their weights.

Waiting for each other after every step would cost more than the steps themselves when other programs use the processors.
"""
import os
import time

import torch


class Together:
    def __init__(self, folder, rank, count, oldest=300):
        self.folder, self.rank, self.count, self.oldest = folder, rank, count, oldest
        if count > 1:
            os.makedirs(folder, exist_ok=True)

    def _name(self, k):
        return f'{self.folder}/part{k}.pt'

    @torch.no_grad()
    def mix(self, net, names):
        """Replaces the weights called `names` by the mean of ours and the latest ones of the others."""
        if self.count < 2:
            return
        now = net.state_dict()
        mine = {k: now[k] for k in names if now[k].dtype.is_floating_point}
        torch.save(mine, self._name(self.rank) + '.new')
        os.replace(self._name(self.rank) + '.new', self._name(self.rank))
        all_parts = [mine]
        for k in range(self.count):
            f = self._name(k)
            if k != self.rank and os.path.exists(f) and time.time() - os.path.getmtime(f) < self.oldest:
                all_parts.append(torch.load(f, map_location='cpu', weights_only=True))
        for k, v in mine.items():
            v.copy_(sum(p[k] for p in all_parts) / len(all_parts))
