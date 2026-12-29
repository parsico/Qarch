"""Collect license notices for modules linked into QarchCore."""
import pathlib
import shutil
import subprocess
import sys

destination = pathlib.Path(sys.argv[1])
destination.mkdir(parents=True, exist_ok=True)
modules = subprocess.check_output([
    'go', 'list', '-mod=readonly', '-tags', 'with_quic,with_utls,with_wireguard',
    '-deps', '-f', '{{if .Module}}{{.Module.Path}}|{{.Module.Dir}}{{end}}', '.'
], cwd='core/macos', text=True)
index = []
for entry in sorted(set(modules.splitlines())):
    if '|' not in entry:
        continue
    name, directory = entry.split('|', 1)
    if not directory:
        continue
    source = pathlib.Path(directory)
    target = destination / name.replace('/', '__')
    licenses = {p for pattern in ('LICENSE*', 'COPYING*', 'NOTICE*') for p in source.glob(pattern) if p.is_file()}
    target.mkdir(parents=True, exist_ok=True)
    for license_file in sorted(licenses):
        shutil.copy2(license_file, target / license_file.name)
    index.append(name + ': ' + ', '.join(p.name for p in sorted(licenses)))
(destination / 'INDEX.txt').write_text('\n'.join(index) + '\n', encoding='utf-8')
