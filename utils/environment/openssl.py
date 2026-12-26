"""Install the engine's pinned static OpenSSL libraries for MSVC."""

import hashlib
import json
import re
import tempfile
import zipfile
from pathlib import Path

from utils.environment.http_download import download_file

PACKAGES = Path(__file__).resolve().parents[1] / '.pack' / 'openssl'
RELEASES = 'https://github.com/J-CITY/IkigaiEngine/releases/download'
REQUIRED = {'LICENSE.txt', 'include/openssl/ssl.h', 'include/openssl/opensslv.h',
            'lib/libcrypto.lib', 'lib/libssl.lib', 'debug/lib/libcrypto.lib', 'debug/lib/libssl.lib'}


def _sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def _installed(install, checksum):
    try:
        manifest = json.loads((install / 'manifest.json').read_text(encoding='utf-8'))
        if manifest['archive_sha256'] != checksum:
            return False
        files = manifest['files']
        return (isinstance(files, dict) and REQUIRED.issubset(files)
                and all(_allowed(name) and _sha256(install / name) == digest
                        for name, digest in files.items()))
    except (OSError, ValueError, KeyError, TypeError):
        return False


def _allowed(name):
    return name in REQUIRED or re.fullmatch(r'include/openssl/[a-zA-Z0-9_]+\.h', name) is not None


def _unpack(archive, stage, checksum):
    files = {}
    with zipfile.ZipFile(archive) as bundle:
        for entry in bundle.infolist():
            # ZipInfo.filename can normalize Windows separators or strip a NUL suffix.
            name = entry.orig_filename
            if not _allowed(name) or name in files or not entry.file_size:
                raise RuntimeError(f'Unexpected file in OpenSSL package: {name}')
            path = stage / name
            path.parent.mkdir(parents=True, exist_ok=True)
            data = bundle.read(entry)
            path.write_bytes(data)
            files[name] = hashlib.sha256(data).hexdigest()
    if not REQUIRED.issubset(files):
        raise RuntimeError(f'Incomplete OpenSSL package: {archive}')
    manifest = {'archive_sha256': checksum, 'files': files}
    (stage / 'manifest.json').write_text(json.dumps(manifest, indent=2), encoding='utf-8')


def ensure_windows_package(architecture):
    spec = json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))
    arch = architecture.lower()
    if arch not in spec['sha256']:
        raise ValueError(f'No Windows OpenSSL package for {architecture}. Set OPENSSL_ROOT_DIR for that target.')
    checksum = spec['sha256'][arch]
    tag = spec['tag']
    cache = PACKAGES / tag
    install = cache / arch
    if _installed(install, checksum):
        return install

    archive = cache / f'openssl-windows-{arch}.zip'
    cache.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=cache) as temp:
        stage = Path(temp) / 'package'
        if not archive.is_file() or _sha256(archive) != checksum:
            url = f'{RELEASES}/{tag}/{archive.name}'
            print(f'Downloading {url}', flush=True)
            partial = Path(temp) / archive.name
            download_file(url, partial)
            if _sha256(partial) != checksum:
                raise RuntimeError(f'OpenSSL release SHA-256 mismatch: {url}')
            partial.replace(archive)

        _unpack(archive, stage, checksum)
        # Only replace a broken installation after the complete package is verified.
        if install.exists():
            install.rename(Path(temp) / 'previous')
        stage.rename(install)
    print(f'Installed {tag} for {arch} in {install}')
    return install
