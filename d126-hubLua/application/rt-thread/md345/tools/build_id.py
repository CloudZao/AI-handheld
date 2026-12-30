# SPDX-License-Identifier: GPL-3.0-or-later
"""Identify the product overlay, including the fixed SDK baseline and local settings."""
from pathlib import Path
import hashlib

SDK_REV = '8e0607f7fa1e630a72b86e0e19f53f4bcabf2523'
APP = Path('application/rt-thread/md345')

def source_digest(base):
    sdk = base / 'd126-hubLua'
    files = (base / '开源文件清单.txt').read_text(encoding='utf8').splitlines()
    if (sdk / APP / 'config/cloudzao_local.h').is_file():
        files.append((APP / 'config/cloudzao_local.h').as_posix())
    if not files or len(set(files)) != len(files):
        raise ValueError('Missing or duplicate build input')
    h = hashlib.sha256(('D126-v1/' + SDK_REV + '\n').encode())
    for name in sorted(files):
        if not name or Path(name).anchor or '..' in Path(name).parts:
            raise ValueError('Invalid build input')
        data = (sdk / name).read_bytes()
        # The public Wi-Fi patch is applied to a checkout with LF line endings.
        if name.startswith('bsp/peripheral/wireless/aic8800/'):
            data = data.replace(b'\r\n', b'\n')
        h.update(name.encode('utf8') + b'\0' + hashlib.sha256(data).digest())
    return h.hexdigest()

def metadata(digest, version, image, package):
    return dict(version=version, build=digest[:16], sdk=SDK_REV, source_sha256=digest,
                image_sha256=hashlib.sha256(image).hexdigest(),
                ota_sha256=hashlib.sha256(package).hexdigest())

def check_build(os_image, digest):
    if b'[hw] build=' + digest[:16].encode('ascii') + b'\n' not in os_image:
        raise ValueError('OS does not match current sources. Rebuild before packaging.')

if __name__ == '__main__':
    base = Path(__file__).resolve().parents[5]
    build = source_digest(base)[:16]
    dest = base / 'd126-hubLua' / APP / 'core/hub_build.inc'
    data = ('#define HUB_BUILD "' + build + '"\n').encode('ascii')
    if not dest.exists() or dest.read_bytes() != data:
        dest.write_bytes(data)
    print('D126 build', build)
