import json
import os
import runpy
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path


PRECACHE = Path(__file__).resolve().parents[1] / 'precache' / 'precache'


class PrecacheSelectionTest(unittest.TestCase):
    def test_program_recipes_preserve_static_state_and_require_complete_headers(self):
        create_shader = runpy.run_path(str(PRECACHE.with_name('inventory_test.py')))['create_compute_shader']
        shader = bytearray(create_shader())
        struct.pack_into('<I', shader, 96 + 3 * 8 + 4, 0xc3 << 12 | 7)
        struct.pack_into('<I', shader, 96 + 4 * 8 + 4, 6 << 15 | 2 << 1)
        struct.pack_into('<I', shader, len(shader) - 68, 1 << 15)
        other_wave = bytearray(shader)
        struct.pack_into('<I', other_wave, len(shader) - 68, 0)
        same_state = bytearray(shader)
        struct.pack_into('<I', same_state, len(shader) - 68, 1 << 15 | 1 << 5)
        graphics = bytearray(shader)
        graphics[90] = 1
        graphics[-59] = 42

        hash_code = runpy.run_path(str(PRECACHE.parents[1] / 'compute_recipes.py'))['load_xxh3']()
        compute_hash, graphics_hash = [hash_code(bytes(record[-64:-48]), 16) for record in (shader, graphics)]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = root / 'fixture.code'
            store.write_bytes(struct.pack('<Q', 0x3145444F4359544B) +
                              b''.join(struct.pack('<QII', code, 4, 1) + b'x' for code in (compute_hash, graphics_hash)))
            headers = root / 'headers.bin'
            output = root / 'recipes.txt'
            command = [sys.executable, str(PRECACHE.parents[1] / 'compute_recipes.py'), str(store),
                       str(headers), '--per-program', '--output', str(output)]
            headers.write_bytes(shader + other_wave + same_state)
            failed = subprocess.run(command, capture_output=True, text=True)
            self.assertIn('1 store programs lack creation headers', failed.stderr)
            self.assertFalse(output.exists())
            headers.write_bytes(shader + other_wave + same_state + graphics)
            subprocess.run(command, check=True, capture_output=True)
            self.assertEqual(output.read_text(encoding='utf-8').splitlines(), [
                'kyty compute recipes 2',
                f'{compute_hash:016x} 8 4 1 798720 196612 0 0 ; 8 4 1 798720 196612 32768 0',
            ])
            reader = runpy.run_path(str(PRECACHE))['read_recipes']
            self.assertEqual(len(reader(output, None)[compute_hash]), 2)

    def test_translations_wait_for_the_admission_reserve(self):
        script = runpy.run_path(str(PRECACHE))
        reserve = script['memory_reserve']
        with unittest.mock.patch.dict(os.environ):
            os.environ.pop('KYTY_ADMISSION_RESERVE_MB', None)
            self.assertEqual([reserve(total) for total in (8, 16, 32, 64, 128)], [4, 4, 6.4, 12, 12])
            for setting, expected in (('2048', 2), ('512', 0.5), ('0', 4), ('-1', 4), ('2g', 4), ('', 4)):
                os.environ['KYTY_ADMISSION_RESERVE_MB'] = setting
                self.assertEqual(reserve(16), expected, setting)
        total, available = script['windows_memory' if os.name == 'nt' else 'linux_memory']()
        self.assertGreater(total, 0)
        self.assertGreaterEqual(total, available)

    def test_generic_draws_preserve_render_signatures(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = root / 'fixture_1.code'
            store.write_bytes(struct.pack('<Q', 0x3145444F4359544B) +
                              b''.join(struct.pack('<QII', code, 1, 1) + b'x' for code in (1, 2, 3)))
            manifest = root / 'input.kpm'
            manifest.write_text('# kyty pipeline manifest v1\n'
                                'M a vs code=0000000000000001 cur=6 wave=32 clip=1 sb=-\n'
                                'M b vs code=0000000000000001 cur=17 clip=1 wave=32 sb=st:4\n'
                                'M c ps code=0000000000000002 cur=12 ss=-\n'
                                'M d cs code=0000000000000003\n'
                                'P v=a p=c c0=R8Unorm\nP c0=R8Unorm p=c v=b\n'
                                'P v=b p=c c0=R8Uint plain\n')
            output = root / 'prepared'
            command = [sys.executable, str(PRECACHE), 'prepare-graphics', str(store), str(manifest), str(output)]
            subprocess.run(command, check=True)
            cache = output / '_PipelineCache'
            lines = (cache / 'fixture_1.graphics.kpm').read_text().splitlines()
            self.assertEqual(len(lines), 5)
            vs, ps = [next(line for line in lines if f' {stage} ' in line) for stage in ('vs', 'ps')]
            self.assertTrue(vs.endswith('cur=33 gg clip=1 wave=32'))
            self.assertTrue(ps.endswith('cur=19 gg'))
            prefix = f'P v={vs.split()[1]} p={ps.split()[1]}'
            self.assertEqual(set(lines[-2:]), {prefix + ' c0=R8Unorm', prefix + ' c0=R8Uint plain'})
            self.assertEqual((cache / 'fixture_1.code').read_bytes(), store.read_bytes()[:-17])
            missing = root / 'missing'
            store.write_bytes(store.read_bytes()[:25])
            self.assertNotEqual(subprocess.run(command[:-1] + [str(missing)], capture_output=True).returncode, 0)
            self.assertFalse(missing.exists())

    def test_selects_shipped_compute_gaps_and_ranks_complete_reflection(self):
        texture_free, legacy_free, textured, legacy_textured, unknown, existing, graphics, no_recipe = (
            f'{i:016x}' for i in range(1, 9)
        )
        passes = [
            {'cs': {'code': unknown, 'reflected_texture_count': 0}},
            {'cs': {'code': unknown}},
            {'cs': {'code': textured, 'reflected_texture_count': 0}},
            {'cs': {'code': textured, 'reflected_texture_count': 2}},
            {'cs': {'code': legacy_textured, 'resources': [{'kind': 2, 'category': 0, 'texture_dimension': None}]}},
            {'cs': {'code': texture_free, 'reflected_texture_count': 0}},
            {'cs': {'code': legacy_free, 'resources': []}},
            {'cs': {'code': existing, 'reflected_texture_count': 0}},
            {'vs': {'code': graphics, 'reflected_texture_count': 0}},
            {'cs': {'code': no_recipe, 'reflected_texture_count': 0}},
        ]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            inventory = root / 'graphics-passes.json'
            recipes = root / 'compute-recipes.txt'
            manifest = root / 'existing.kpm'
            selection = root / 'selection.txt'
            inventory.write_text(json.dumps({'bundles': [{'effects': [{'passes': [
                {'shaders': stages} for stages in passes
            ]}]}]}))
            recipes.write_text('kyty compute recipes 1\n' + ''.join(
                f'{digest} 32 1 1 0 0 0 0\n' for digest in
                (unknown, textured, legacy_textured, texture_free, legacy_free, existing, graphics)
            ))
            manifest.write_text(f'# kyty pipeline manifest v1\nM g vs code={texture_free}\nM c cs code={existing}\n')
            command = [sys.executable, str(PRECACHE), '--binary', str(root / 'missing'), 'select',
                       str(inventory), str(recipes), '--existing', str(manifest)]
            all_gaps = subprocess.check_output(command, text=True)
            self.assertEqual(all_gaps.splitlines(), [texture_free, legacy_free, legacy_textured, textured, unknown])
            subprocess.run([*command, '--texture-free', '--limit', '1', '--output', str(selection)], check=True)
            self.assertEqual(selection.read_text(), f'{texture_free}\n')


    def test_recovers_only_new_recipes_and_requires_matching_native_save(self):
        recover = PRECACHE.with_name('recover_observed_recipes.py')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            baseline, observed, output = (root / name for name in ('baseline', 'observed', 'recovered'))
            baseline.mkdir()
            observed.mkdir()
            stem = 'fixture_1.00'
            manifest, use, code = (stem + suffix for suffix in ('.kpm', '.use', '.code'))
            header = '# kyty pipeline manifest v1\n'
            original = 'M 000000000001 cs code=0000000000000001\n'
            addition = 'M 000000000002 cs code=0000000000000002\n'
            (baseline / manifest).write_text(header + original)
            (observed / manifest).write_text(header + original + addition)
            usage = '# kyty shader use order v1\nS\n'
            (baseline / use).write_text(usage + '0000000000000001\n')
            (observed / use).write_text(usage + '0000000000000001\n0000000000000002\n')
            guest_code = b'KTYCODE1' + b''.join(struct.pack('<QII', digest, 1, 1) + b'x' for digest in (1, 2))
            (observed / code).write_bytes(guest_code)
            (observed / (stem + '.shaders')).write_bytes(b'compiled artifact')
            log = root / 'stderr.log'
            native_save = ' (2 modules, 0 pipelines, 1 KB; 1 modules and 0 pipelines new in this session; ...)\n'
            log.write_text('Pipeline manifest: wrote _PipelineCache\\wrong_title.kpm' + native_save)
            command = [sys.executable, str(recover), '--baseline', str(baseline), '--observed', str(observed),
                       '--log', str(log), '--output', str(output), '--use', 'observed', '--stem', stem]
            failed = subprocess.run(command, capture_output=True, text=True)
            self.assertIn('no matching complete native save', failed.stderr)
            self.assertFalse(output.exists())

            log.write_text('Pipeline manifest: wrote _PipelineCache\\' + manifest + native_save)
            subprocess.run(command, check=True, capture_output=True, text=True)
            cache = output / '_PipelineCache'
            self.assertEqual(set(path.name for path in cache.iterdir()), {manifest, use, code})
            self.assertEqual((cache / manifest).read_text(), header + original + addition)
            self.assertEqual((cache / code).read_bytes(), guest_code)
            self.assertEqual((cache / use).read_text(), (observed / use).read_text())
            receipt = json.loads((output / 'receipt.json').read_text())
            self.assertEqual(receipt['observed_new'], {'modules': 1, 'graphics_pipelines': 0, 'modules_by_stage': {'cs': 1}})

    def test_observed_recipe_recovery_rejects_unsafe_stems(self):
        recover = PRECACHE.with_name('recover_observed_recipes.py')
        with tempfile.TemporaryDirectory() as tmp:
            command = [sys.executable, str(recover), '--baseline', tmp, '--observed', tmp, '--log', tmp,
                       '--output', str(Path(tmp) / 'new'), '--stem']
            for stem in ('../outside', 'drive:stream', 'dir\\stem', 'CON', 'name.'):
                with self.subTest(stem=stem):
                    failed = subprocess.run([*command, stem], capture_output=True, text=True)
                    self.assertEqual(failed.returncode, 2)
                    self.assertIn('single safe cache stem', failed.stderr)
            self.assertFalse((Path(tmp) / 'new').exists())

    @unittest.skipUnless(os.name == 'nt', 'Windows junctions and batch files')
    def test_inventory_passes_the_assets_path_as_given_on_windows(self):
        import _winapi
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            real = root / 'real-assets'
            real.mkdir()
            (real / 'data.bin').write_bytes(b'data')
            through = root / 'through'
            _winapi.CreateJunction(str(real), str(through))
            marker = root / 'ran.txt'
            fake_binary = root / 'fake-precache.cmd'
            fake_binary.write_text(f'@echo off\r\necho %~2>"{marker}"\r\nexit /b 99\r\n')
            res = subprocess.run([sys.executable, str(PRECACHE), '--binary', str(fake_binary),
                                  'inventory', 'through', str(root / 'out')], capture_output=True, text=True, cwd=root)
            self.assertEqual(res.returncode, 99, res.stderr)
            self.assertEqual(marker.read_text().strip(), os.path.abspath(through))

    @unittest.skipIf(os.name == 'nt', 'POSIX symlinks and shell scripts')
    def test_inventory_refuses_symlinked_assets_tree_and_suggests_real_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            real = root / 'real-assets'
            (real / 'sub').mkdir(parents=True)
            (real / 'data.bin').write_bytes(b'data')
            (real / 'sub' / 'more.bin').write_bytes(b'more')
            marker = root / 'ran.txt'
            fake_binary = root / 'fake-precache'
            fake_binary.write_text(f'#!/bin/sh\nprintf "%s\\n" "$@" > "{marker}"\nexit 99\n')
            fake_binary.chmod(fake_binary.stat().st_mode | stat.S_IEXEC)

            flat = root / 'app0-flat'
            flat.mkdir()
            (flat / 'param.json').write_text('{}')
            (flat / 'data.bin').symlink_to(real / 'data.bin')
            (flat / 'sub').symlink_to(real / 'sub')
            flat_out = root / 'out-flat'
            res = subprocess.run([sys.executable, str(PRECACHE), '--binary', str(fake_binary),
                                  'inventory', str(flat), str(flat_out)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 66)
            self.assertIn('2 symbolic link(s)', res.stderr)
            self.assertIn(str(real), res.stderr)
            self.assertFalse(marker.exists())
            self.assertFalse(flat_out.exists())

            nested = root / 'app0-nested'
            (nested / 'sub').mkdir(parents=True)
            (nested / 'param.json').write_text('{}')
            (nested / 'sub' / 'more.bin').symlink_to(real / 'sub' / 'more.bin')
            nested_out = root / 'out-nested'
            res = subprocess.run([sys.executable, str(PRECACHE), '--binary', str(fake_binary),
                                  'inventory', str(nested), str(nested_out)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 66)
            self.assertIn('1 symbolic link(s)', res.stderr)
            self.assertIn(str(real), res.stderr)
            self.assertFalse(marker.exists())
            self.assertFalse(nested_out.exists())

            top_link = root / 'app0-link'
            top_link.symlink_to(real)
            top_out = root / 'out-top'
            res = subprocess.run([sys.executable, str(PRECACHE), '--binary', str(fake_binary),
                                  'inventory', str(top_link), str(top_out)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 99)
            self.assertTrue(marker.exists())
            self.assertIn(str(real), marker.read_text().splitlines())

    @unittest.skipIf(os.name == 'nt', 'build-precache is a bash script')
    def test_build_precache_handles_symlinked_root_and_reports_errors(self):
        repo_root = PRECACHE.resolve().parents[2]
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp).resolve()
            repo_link = base / 'repo-link'
            repo_link.symlink_to(repo_root)
            script = repo_link / 'tools' / 'precache' / 'build-precache'

            missing_build = base / 'missing-cache'
            missing_build.mkdir()
            res = subprocess.run(['bash', str(script), str(missing_build)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 2)
            self.assertIn('CMakeCache.txt not found', res.stderr)

            empty_build = base / 'empty-cache'
            empty_build.mkdir()
            (empty_build / 'CMakeCache.txt').write_text('OTHER:INTERNAL=1\n')
            res = subprocess.run(['bash', str(script), str(empty_build)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 2)
            self.assertIn('CMAKE_HOME_DIRECTORY missing', res.stderr)

            other_src = base / 'other-src'
            other_src.mkdir()
            wrong_build = base / 'wrong-build'
            wrong_build.mkdir()
            (wrong_build / 'CMakeCache.txt').write_text(f'CMAKE_HOME_DIRECTORY:INTERNAL={other_src}\n')
            res = subprocess.run(['bash', str(script), str(wrong_build)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 2)
            self.assertIn('belongs to', res.stderr)
            self.assertIn(str(repo_root), res.stderr)

            matching_build = base / 'matching-build'
            matching_build.mkdir()
            (matching_build / 'CMakeCache.txt').write_text(f'CMAKE_HOME_DIRECTORY:INTERNAL={repo_root}\n')
            custom_out = base / 'custom-out'
            env = dict(os.environ, CXX='false')
            res = subprocess.run(['bash', str(script), str(matching_build), str(custom_out)],
                                 capture_output=True, text=True, env=env)
            self.assertEqual(res.returncode, 1)
            self.assertEqual(res.stderr, '')
            self.assertTrue(custom_out.is_dir())


if __name__ == '__main__':
    unittest.main()
