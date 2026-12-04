"""Gurobi control provenance tests; no solver, license or archived data required."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import static_gap_baseline as b


class GurobiEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.out = self.root / 'out'
        self.record = dict(baselineTag=b.TAG)
        self.texts = {
            b.MACRO: 'constexpr VRPTW_TYPE vrptw_type{VRPTW_TYPE::SINGLE_RESOURCE};\n'
                     'constexpr int NODE_MEMORY_ROUTE_LENGTH{30};\n',
            b.GUROBI_FINDER: 'set(GUROBI_ROOT "/Library/gurobi1300/macos_universal2")\n'
                            '# preserved body\n',
            'packages/algorithm.cpp': '// preserve original algorithm\n',
        }
        record = self.root / ('reference/benchmark-reference/' + b.TAG + '.json')
        record.parent.mkdir(parents=True)
        record.write_text(json.dumps(self.record), encoding='utf-8')
        self.controls = {}
        self.builds = {}
        for family in b.PROFILES:
            build = self.root / 'archive' / family
            base = self.root / 'base' / family
            base.mkdir(parents=True)
            (base / 'manifest.json').write_text('{}', encoding='utf-8')
            files = {'runtime/cvrp.exe': b'program', 'runtime/gurobi130.dll': b'library',
                     'runtime/model/model.bin': b'model'}
            files.update({'source/' + name:
                          b._expected_gurobi_source(name, text, family, build).encode()
                          for name, text in self.texts.items()})
            commands = [['cmake', '-S', str(build / 'source/packages/application/cvrp'),
                         '-DROUTEOPT_SOLVER=GUROBI', '-DLABEL_ASSIGN_OVERRIDE=640000',
                         '-DCMAKE_BUILD_TYPE=Release', '-DENABLE_VALGRIND_MEM_CHECK=OFF']]
            files['build-commands.json'] = json.dumps(commands).encode()
            for name, contents in files.items():
                p = build / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(contents)
            manifest = dict(head='old-head', base=str(base), baseManifest=b._digest(base / 'manifest.json'),
                            profile=dict(b.PROFILES[family], solver='GUROBI', solverVersion='13.0.0'),
                            frozen={name: b._digest(build / name) for name in files})
            self.builds[family] = (build, manifest)
            self.reseal(family)
        self.addCleanup(mock.patch.stopall)
        mock.patch.object(b, 'GUROBI_CONTROLS', self.controls).start()
        mock.patch.object(b, '_tag_texts', return_value=self.texts).start()
        mock.patch.object(b, '_git', side_effect=lambda root, *args:
                          b'adopted-commit\n' if args[0] == 'rev-parse' else
                          json.dumps(self.record).encode()).start()

    def reseal(self, family):
        build, manifest = self.builds[family]
        for name in manifest['frozen']:
            manifest['frozen'][name] = b._digest(build / name)
        p = build / 'manifest.json'
        p.write_text(json.dumps(manifest), encoding='utf-8')
        digest = b._digest(p)
        (build / 'manifest.sha256').write_text(digest, encoding='utf-8')
        self.controls[family] = (family, digest)

    def run_check(self):
        return b.verify_and_copy_gurobi(self.root, self.out, self.root / 'archive')

    def test_success_and_idempotent_retry(self):
        first = self.run_check()
        self.assertEqual(first, self.run_check())
        self.assertEqual(first['tagCommit'], 'adopted-commit')
        self.assertEqual(set(first['engines']), {'type1', 'type2'})
        for name, digest in first['frozen'].items():
            self.assertEqual(b._digest(self.out / name), digest)

    def test_sidecar_or_frozen_tamper_refused_before_copy(self):
        build, _ = self.builds['type2']
        (build / 'manifest.sha256').write_text('wrong', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'sidecar'):
            self.run_check()
        self.assertFalse(self.out.exists())
        self.reseal('type2')
        (build / 'runtime/cvrp.exe').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'changed'):
            self.run_check()
        self.assertFalse(self.out.exists())

    def test_valid_manifest_does_not_authorize_algorithm_change(self):
        build, _ = self.builds['type2']
        (build / 'source/packages/algorithm.cpp').write_text('// altered', encoding='utf-8')
        self.reseal('type2')
        with self.assertRaisesRegex(ValueError, 'differs from adopted tag'):
            self.run_check()

    def test_finder_exception_is_one_line_not_whole_file(self):
        build, _ = self.builds['type1']
        with (build / ('source/' + b.GUROBI_FINDER)).open('a', encoding='utf-8') as stream:
            stream.write('set(OTHER_FLAGS ON)\n')
        self.reseal('type1')
        with self.assertRaisesRegex(ValueError, 'differs from adopted tag'):
            self.run_check()

    def test_existing_runtime_not_overwritten(self):
        result = self.run_check()
        exe = self.out / result['engines']['type1']['executable']
        exe.write_bytes(b'local change')
        with self.assertRaisesRegex(ValueError, 'changed'):
            self.run_check()
        self.assertEqual(exe.read_bytes(), b'local change')

    def test_unexpected_profile_or_build_flags_refused(self):
        build, manifest = self.builds['type2']
        manifest['profile']['threads'] = 2
        self.reseal('type2')
        with self.assertRaisesRegex(ValueError, 'profile'):
            self.run_check()
        manifest['profile']['threads'] = 1
        path = build / 'build-commands.json'
        path.write_text(path.read_text().replace('640000', '8000000'))
        self.reseal('type2')
        with self.assertRaisesRegex(ValueError, 'build flags'):
            self.run_check()


if __name__ == '__main__':
    unittest.main()
