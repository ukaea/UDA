"""install_plugin must change only the lines it adds or removes in udaPlugins.conf.

Fields 6-8 of a registry line (interface version, cache permission, public use) are per-plugin settings, and the
registry may hold comments and blank lines. Each test runs the script on a copy of a registry that has all of these.
No server is needed. Python 3.6 compatible.

usage: registry_preserve.py <install_plugin script> [unittest options]
"""
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

SCRIPT = None

REGISTRY = (
    "# Server plugin registry \u00e9\u00e8 (non-ASCII)\n"
    "\n"
    "HELP, function, help, libhelp_plugin.so, *, 1, 1, 1, Aide \u00e9l\u00e8ve \u2013 help, HELP::help()\n"
    "# private, not cacheable\n"
    "SECRET, function, secret, libsecret_plugin.so, *, 1, 0, 0, Internal data, SECRET::get()\n"
    "\n"
    "V2PLUGIN, function, v2, libv2_plugin.so, *, 2, 1, 1, Verified claims, V2PLUGIN::who(a, b)\n"
    "  SPACED ,function,spaced,libs.so,*,1,0,1,odd   spacing,  ex\n"
    "# end\n"
)
NEW_FRAGMENT = "NEWP, function, newp, libnewp_plugin.so, *, 2, 1, 1, A, with, commas, NEWP::x(1, 2)\n"
TWO_FRAGMENT = (
    "TWO, function, two, libtwo_plugin.so, *, 2, 1, 1, Two, TWO::a()\n"
    "TWO_ALIAS, function, two, libtwo_plugin.so, *, 2, 1, 1, Alias, TWO_ALIAS::a()\n"
)


class InstallPluginTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        self.conf = os.path.join(self.dir, 'udaPlugins.conf')
        self.write(self.conf, REGISTRY)
        self.write(os.path.join(self.dir, 'udaPlugins_NEWP.conf'), NEW_FRAGMENT)
        self.write(os.path.join(self.dir, 'udaPlugins_TWO.conf'), TWO_FRAGMENT)

    def write(self, path, text):
        with open(path, 'wb') as file:
            file.write(text.encode())

    def read(self):
        with open(self.conf, 'rb') as file:
            return file.read().decode()

    def run_script(self, *args):
        proc = subprocess.run([sys.executable, SCRIPT, '--config-dir', self.dir] + list(args),
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
        return proc.returncode, proc.stdout, proc.stderr

    def assert_ok(self, *args):
        code, out, err = self.run_script(*args)
        self.assertEqual(code, 0, err)
        return out

    def assert_fails_untouched(self, *args):
        before, stat_before = self.read(), os.stat(self.conf)
        code, _, err = self.run_script(*args)
        self.assertNotEqual(code, 0)
        self.assertTrue(err.strip())
        self.assertNotIn('Traceback', err)
        self.assertEqual(self.read(), before)
        stat_after = os.stat(self.conf)
        self.assertEqual((stat_after.st_ino, stat_after.st_mtime_ns), (stat_before.st_ino, stat_before.st_mtime_ns))

    def test_install_keeps_other_lines_and_adds_fragment_verbatim(self):
        self.assert_ok('install', 'newp')
        self.assertEqual(self.read(), REGISTRY + NEW_FRAGMENT)

    def test_uninstall_keeps_other_lines(self):
        self.assert_ok('uninstall', 'secret')
        self.assertEqual(self.read(), REGISTRY.replace(
            "SECRET, function, secret, libsecret_plugin.so, *, 1, 0, 0, Internal data, SECRET::get()\n", ""))

    def test_install_then_uninstall_restores_bytes(self):
        self.assert_ok('install', 'NEWP')
        self.assert_ok('uninstall', 'NEWP')
        self.assertEqual(self.read(), REGISTRY)

    def test_double_install_does_not_duplicate(self):
        self.assert_ok('install', 'NEWP')
        self.assert_fails_untouched('install', 'NEWP')
        self.assertEqual(self.read().count('NEWP,'), 1)

    def test_multi_line_fragment_installs_and_uninstalls_all_lines(self):
        self.assert_ok('install', 'TWO')
        self.assertEqual(self.read(), REGISTRY + TWO_FRAGMENT)
        self.assert_ok('uninstall', 'TWO')
        self.assertEqual(self.read(), REGISTRY)

    def test_uninstall_keeps_an_alias_that_was_edited(self):
        self.assert_ok('install', 'TWO')
        edited = self.read().replace("Alias, TWO_ALIAS", "Alias, 0, TWO_ALIAS")
        self.write(self.conf, edited)
        self.assert_ok('uninstall', 'TWO')
        self.assertEqual(self.read(), REGISTRY + edited.splitlines(True)[-1])

    def test_install_clashing_alias_refused(self):
        self.write(self.conf, REGISTRY + "TWO_ALIAS, function, other, libo.so, *, 1, 1, 1, X, Y\n")
        self.assert_fails_untouched('install', 'TWO')

    def test_uninstall_unknown_plugin(self):
        self.assert_fails_untouched('uninstall', 'NOSUCH')

    def test_no_trailing_newline(self):
        self.write(self.conf, REGISTRY.rstrip('\n'))
        self.assert_ok('install', 'NEWP')
        self.assertEqual(self.read(), REGISTRY + NEW_FRAGMENT)
        self.write(self.conf, REGISTRY.rstrip('\n'))
        self.assert_ok('uninstall', 'SECRET')
        self.assertEqual(self.read(), REGISTRY.rstrip('\n').replace(
            "SECRET, function, secret, libsecret_plugin.so, *, 1, 0, 0, Internal data, SECRET::get()\n", ""))

    def test_crlf_registry_kept(self):
        crlf = REGISTRY.replace('\n', '\r\n')
        self.write(self.conf, crlf)
        self.assert_ok('uninstall', 'SECRET')
        self.assertIn("# end\r\n", self.read())
        self.assertNotIn("SECRET,", self.read())
        self.assertEqual(self.read().count('\r\n'), crlf.count('\r\n') - 1)

    def test_missing_fragment(self):
        self.assert_fails_untouched('install', 'NOFRAG')

    def test_fragment_without_the_plugin(self):
        self.write(os.path.join(self.dir, 'udaPlugins_WRONG.conf'), NEW_FRAGMENT)
        self.assert_fails_untouched('install', 'WRONG')

    def test_missing_registry(self):
        os.unlink(self.conf)
        code, _, err = self.run_script('install', 'NEWP')
        self.assertNotEqual(code, 0)
        self.assertTrue(err.strip())
        self.assertFalse(os.path.exists(self.conf))

    def identity(self, path):
        st = os.stat(path)
        return (st.st_ino, stat.S_IMODE(st.st_mode), st.st_uid, st.st_gid)

    def test_file_identity_preserved(self):
        # Written in place: inode, mode, owner and group (and so ACLs and labels) stay as the administrator set them
        os.chmod(self.conf, 0o640)
        before = self.identity(self.conf)
        self.assert_ok('install', 'NEWP')
        self.assertEqual(self.identity(self.conf), before)
        self.assert_ok('uninstall', 'NEWP')
        self.assertEqual(self.identity(self.conf), before)

    @unittest.skipUnless(hasattr(os, 'link'), 'no hard links')
    def test_hard_link_sees_new_content(self):
        link = os.path.join(self.dir, 'hardlink.conf')
        os.link(self.conf, link)
        self.assert_ok('install', 'NEWP')
        with open(link, 'rb') as file:
            self.assertEqual(file.read().decode(), REGISTRY + NEW_FRAGMENT)

    @unittest.skipUnless(hasattr(os, 'symlink'), 'no symlinks')
    def test_symlinked_registry(self):
        real = os.path.join(self.dir, 'real.conf')
        os.rename(self.conf, real)
        os.symlink(real, self.conf)
        self.assert_ok('install', 'NEWP')
        self.assertTrue(os.path.islink(self.conf))
        with open(real, 'rb') as file:
            self.assertEqual(file.read().decode(), REGISTRY + NEW_FRAGMENT)

    @unittest.skipIf(hasattr(os, 'geteuid') and os.geteuid() == 0, 'root can write a read-only file')
    def test_unwritable_registry_message(self):
        os.chmod(self.conf, 0o444)
        self.assert_fails_untouched('install', 'NEWP')

    def test_list_format(self):
        out = self.assert_ok('list')
        self.assertEqual(out.splitlines(), ['HELP: libhelp_plugin.so', 'SECRET: libsecret_plugin.so',
                                            'V2PLUGIN: libv2_plugin.so', 'SPACED: libs.so'])


if __name__ == '__main__':
    SCRIPT = os.path.abspath(sys.argv.pop(1))
    unittest.main()
