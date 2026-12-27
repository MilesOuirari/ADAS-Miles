"""A stock of prepared samples in the memory of the card.

Reading and unpacking a file costs the processor several milliseconds, so two weak cores cannot feed a card. Threads put new
samples into the stock as fast as they can, in place of the oldest ones; every training step draws its batch from the stock
and changes it anew. The card never waits; if the processor is slow, a sample is used a few times more, each time in another
view, light and weather.
"""
import queue
import threading
import time

import numpy as np
import torch


class Pool:
    """`make(rng)` returns one sample as dict: arrays of a fixed shape go to the card, everything in `kept` stays here.

    pool['name'] is the array on the card [size, ...], pool.known['name'] the values that stayed (numbers as numpy array,
    others as list). `make` may return None: then it is asked again.
    """

    def __init__(self, make, size, device, kept=(), threads=2, seed=0):
        self.size, self.device, self.kept = size, device, kept
        self.arrays, self.known, self.filled, self.next, self.taken = {}, {}, 0, 0, 0
        self.queue, self.stop, self.error = queue.Queue(32), threading.Event(), None
        self.threads = [threading.Thread(target=self.work, args=(make, np.random.default_rng([seed, k])), daemon=True) for k in range(threads)]
        for t in self.threads:
            t.start()

    def __getitem__(self, name):
        return self.arrays[name]

    def work(self, make, rng):
        try:
            while not self.stop.is_set():
                item = make(rng)
                while item is not None and not self.stop.is_set():
                    try:
                        self.queue.put(item, timeout=0.5)
                        break
                    except queue.Full:
                        pass
        except Exception as e:                                # shown by the training, a silent thread would hang it
            self.error = e

    def put(self, items):
        slots = [(self.next + k) % self.size for k in range(len(items))]
        if not self.arrays:
            for name, v in items[0].items():
                if name in self.kept:
                    self.known[name] = np.zeros(self.size) if isinstance(v, (int, float, np.number)) else [None] * self.size
                else:
                    v = torch.as_tensor(v)
                    self.arrays[name] = torch.zeros((self.size, *v.shape), dtype=v.dtype, device=self.device)
        at = torch.tensor(slots, device=self.device)
        for name, v in self.arrays.items():
            new = torch.from_numpy(np.stack([np.asarray(i[name]) for i in items]))
            v[at] = new.to(self.device)
        for name, v in self.known.items():
            for slot, i in zip(slots, items):
                v[slot] = i[name]
        self.next = (self.next + len(items)) % self.size
        self.filled, self.taken = min(self.size, self.filled + len(items)), self.taken + len(items)

    def refill(self, most=24):
        """Takes what the threads have ready, without waiting."""
        items = []
        while len(items) < min(most, self.size):
            try:
                items.append(self.queue.get_nowait())
            except queue.Empty:
                break
        if self.error:
            raise self.error
        if items:
            self.put(items)
        return len(items)

    def wait(self, count):
        while self.filled < min(count, self.size):
            if not self.refill():
                time.sleep(0.01)

    def close(self):
        self.stop.set()
        for t in self.threads:
            t.join()
        self.arrays.clear()


def draw(rng, pool, n):
    """n different places of the stock."""
    return rng.permutation(pool.filled)[:n] if n <= pool.filled else rng.integers(0, pool.filled, n)
