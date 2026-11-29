#!/usr/bin/env python3
"""Host-side Z3 Mini acceptance: identity gate, FTP roundtrip, native SHA/batch.

Credentials are prompted or read from stdin; never command-line arguments.
The optional emulator mode uses existing SLIRP redirects and a virtual callback.
"""
import argparse
import ftplib
import getpass
import hashlib
import ipaddress
import json
import os
from pathlib import Path
import re
import shlex
import socket
import subprocess
import sys
import tempfile
import time
import uuid


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for b in iter(lambda: f.read(1024 * 1024), b''):
            h.update(b)
    return h.hexdigest()


class SlirpFTP(ftplib.FTP):
    def makeport(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            s.settimeout(self.timeout)
            s.bind(('127.0.0.1', 0))
            s.listen(1)
            self.sendport('10.0.2.2', s.getsockname()[1])
            return s
        except Exception:
            s.close()
            raise


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--host', required=True, type=ipaddress.IPv4Address)
    p.add_argument('--file', required=True, type=Path)
    p.add_argument('--emulator', action='store_true')
    p.add_argument('--password-stdin', action='store_true')
    p.add_argument('--known-hosts', type=Path, default=Path.home() / '.ssh/known_hosts')
    p.add_argument('--report', required=True, type=Path)
    a = p.parse_args()
    if not a.file.is_file() or not 0 < a.file.stat().st_size <= 32 * 1024 * 1024:
        p.error('source must be a regular test file of 1 byte through 32 MiB')
    if a.report.exists():
        p.error('report exists; inspect the prior result instead of overwriting it')
    password = sys.stdin.readline().rstrip('\n') if a.password_stdin else getpass.getpass('AMIX root password: ')
    if not password:
        p.error('empty password')
    host = str(a.host)
    remote = '/opt/zzd/z3mini/roundtrip-' + uuid.uuid4().hex + '.bin'
    result = {'host': host, 'mode': 'emulator' if a.emulator else 'hardware',
              'bytes': a.file.stat().st_size, 'remote': remote, 'result': 'incomplete'}
    phase = 'identity'
    with tempfile.TemporaryDirectory(prefix='zz-roundtrip-') as td:
        tmp = Path(td)
        secret = tmp / 'password'
        fd = os.open(secret, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, 'w') as f:
            f.write(password + '\n')
        ask = tmp / 'askpass'
        ask.write_text('#!/usr/bin/env python3\nimport os\nfrom pathlib import Path\nprint(Path(os.environ["ZZ_PASSWORD_FILE"]).read_text().rstrip("\\n"))\n')
        ask.chmod(0o700)
        env = os.environ.copy()
        env.update(SSH_ASKPASS=str(ask), SSH_ASKPASS_REQUIRE='force',
                   ZZ_PASSWORD_FILE=str(secret), DISPLAY=env.get('DISPLAY', ':1'))
        em = ' --emulator' if a.emulator else ''

        def ssh(command):
            r = subprocess.run(['ssh', '-T', '-p', '2224' if a.emulator else '22',
                                '-o', 'ConnectTimeout=8', '-o', 'NumberOfPasswordPrompts=1',
                                '-o', 'StrictHostKeyChecking=accept-new',
                                '-o', 'UserKnownHostsFile=' + str(a.known_hosts),
                                'root@' + host, command], stdin=subprocess.DEVNULL,
                               capture_output=True, text=True, env=env, timeout=360)
            if r.returncode:
                raise RuntimeError('SSH command failed: ' + (r.stdout + r.stderr).replace(password, '[redacted]'))
            return r.stdout

        def ftp():
            f = SlirpFTP() if a.emulator else ftplib.FTP()
            f.connect(host, 2124 if a.emulator else 21, timeout=60)
            f.login('root', password)
            f.set_pasv(False)
            return f

        try:
            identity = ssh('test -f /opt/zzd/z3mini/image.info || exit 2; '
                           'cat /opt/zzd/z3mini/image.info; /opt/zzd/zzd' + em + ' info')
            m = re.search(r'D_CONFIG io=1 emulator=([01]) base=0x([0-9a-fA-F]+)', identity)
            if 'ZZ9000 Z3B' not in identity or not m or int(m[1]) != int(a.emulator) or int(m[2], 16) < 0x10000000:
                raise RuntimeError('target is not the intended active Z3B Mini/dialect; no upload performed')
            result['identity'] = identity
            expected = digest(a.file)
            result['source_sha256'] = expected
            phase = 'FTP roundtrip'
            f = ftp()
            try:
                # UUID path is owned by this run, never an existing user filename.
                t = time.monotonic()
                with a.file.open('rb') as src:
                    f.storbinary('STOR ' + remote, src, 65536)
                result['upload_seconds'] = time.monotonic() - t
                t = time.monotonic()
                back = tmp / 'return.bin'
                with back.open('wb') as out:
                    f.retrbinary('RETR ' + remote, out.write, 65536)
                result['download_seconds'] = time.monotonic() - t
                result['return_sha256'] = digest(back)
                if back.stat().st_size != result['bytes'] or result['return_sha256'] != expected:
                    raise RuntimeError('FTP return length or SHA256 mismatch')
            finally:
                f.close()
            phase = 'native batch and SHA256'
            output = ssh('/opt/zzd/zznetcheck' + em + ' ' + shlex.quote(remote))
            result['native_output'] = output
            match = re.search(r'^([0-9a-f]{64})  ' + re.escape(remote) + r'$', output, re.M)
            if not match or match[1] != expected:
                raise RuntimeError('native SHA256 missing or different')
            result['native_sha256'] = match[1]
            phase = 'cleanup'
            f = ftp()
            try:
                f.delete(remote)  # only the unique payload created by this run
                result['payload_removed'] = True
            finally:
                f.close()
            result['result'] = 'passed'
        except Exception as e:
            result.update(result='failed', phase=phase, error=str(e).replace(password, '[redacted]'))
        finally:
            a.report.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps({k: v for k, v in result.items() if k not in ('native_output', 'identity')}))
    return 0 if result['result'] == 'passed' else 1


if __name__ == '__main__':
    sys.exit(main())
