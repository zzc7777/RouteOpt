"""Fractional repair supervision and the no-repair option (PyTorch CPU)."""
import math
import unittest

import numpy as np
import torch

from train25 import choice_loss
from policy_check25 import posterior


class Choice(unittest.TestCase):
    def test_log_likelihood_and_gradient(self):
        # (a,b) with mass .20 + .30 and (c,) with mass .25.
        # The second row has only one family. Its unused slots are padding.
        a = torch.tensor([[math.log(2), math.log(3), 0.], [0., 0., -1.e8]],
                         dtype=torch.float64, requires_grad=True)
        y = torch.tensor([[.20, .30, .25], [0., 1., 0.]], dtype=torch.float64)
        fam = torch.tensor([[[0, 1], [2, -1]], [[0, 1], [-1, -1]]])
        loss = choice_loss(a, y, fam)
        manual = [math.log(6)-.2*math.log(2)-.3*math.log(3)+math.log(2), math.log(3)]
        np.testing.assert_allclose(loss.detach(), manual, atol=1.e-12)
        loss.sum().backward()
        np.testing.assert_allclose(a.grad, [[2/6-.2, 3/6-.3, .5-.25], [1/3, -2/3, 0.]], atol=1.e-12)

    def test_order_origin_and_event(self):
        edits = [(4, (2,3)), (0, (2,7,3)), (4, (3,2)), (1, (7,2,3))]
        logs = np.log([2., 3., 5., 4.])
        np.testing.assert_allclose(np.exp(posterior(logs, edits, 7)), [.2,.3,5/6,.4], rtol=2.e-7)
        with self.assertRaises(ValueError):
            posterior([0.], [(0,(7,))], 7)

    def test_extreme_logits(self):
        keys = [(1,(4,5)), (0,(4,5,9)), (1,(1,9))]
        prob = posterior([1000.,1000.,-2000.], keys, 9)
        np.testing.assert_allclose(prob, [-math.log(2), -math.log(2), -2000.], atol=1.e-6)


if __name__ == '__main__':
    unittest.main()
