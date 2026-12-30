"""Only disambiguate exact duplicate status fields, never infer a solved day."""
from pathlib import Path
import unittest,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'src'))
from recheck21 import disambiguate

DATA = (b'SOLVE stage=0 status=Optimal executed=true message="ok"\r\n'
        b'SOLVE stage=1 status=TimeLimit executed=false lb=90 ub=98 message="CPLEX LP status=11"\r\n'
        b'SUMMARY status=StoppedTimeLimit complete=false stage=1 bp_status=TimeLimit message="limit"\r\n')
ROWS = [dict(stage=0,status='Optimal'),dict(stage=1,status='TimeLimit')]

class TestMessages(unittest.TestCase):
    def test_terminal_timeout(self):
        clean,stage = disambiguate(DATA,ROWS,4)
        self.assertEqual(stage,1)
        self.assertEqual(clean, DATA.replace(b'LP status=11',b'LP status 11'))

    def test_disagreement(self):
        for original, other in [(b'status=11',b'status=99'),(b'executed=false',b'executed=true'),
               (b'bp_status=TimeLimit',b'bp_status=Optimal'),(b'complete=false',b'complete=true'),
               (b'status=TimeLimit executed',b'status=Optimal executed')]:
            self.assertRaises(ValueError,disambiguate,DATA.replace(original,other),ROWS,4)
        self.assertRaises(ValueError,disambiguate,DATA,ROWS,0)
        self.assertRaises(ValueError,disambiguate,DATA,ROWS[:1],4)

if __name__=='__main__':
    unittest.main()
