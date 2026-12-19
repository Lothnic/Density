"""Packaging: pattern allowlist, private/outside refusal, Windows layout, version, desktop entry."""
import configparser,os,shutil,subprocess,tempfile,zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

here=Path(__file__).resolve().parent
ver=(here/'VERSION').read_text().strip()
assert ver=='1.0.0'
for s in ('package.sh','package_appimage.sh','package_windows.sh'):
    assert '0.4.0' not in (here/s).read_text()
    subprocess.run(['sh','-n',str(here/s)],check=True)
entry=configparser.ConfigParser(interpolation=None);entry.optionxform=str
entry.read(here/'lumen-desk.desktop')
d=entry['Desktop Entry']
assert d['Type']=='Application' and d['Name']=='Lumen Desk' and d['Icon']=='lumen-desk'
assert ET.parse(here/'lumen-desk.svg').getroot().tag.endswith('svg')

with tempfile.TemporaryDirectory() as t:
    t=Path(t);src=t/'CoreDesk';out=t/'out';out.mkdir()
    files={'main.py':'','new_module.py':'','requirements.txt':'numpy\n','VERSION':ver+'\n',
           'bin/liblumencore.so':'x','Look.cube':'','theme.qss':'','recipes/warm.json':'{}',
           'native/film.cpp':'','native/extra.inc':'',
           '_private_assets/private_stocks.py':'','build/liblumencore.so':'','.venv/x.py':'',
           'photo.png':'','recipes/__pycache__/a.pyc':''}
    for k,v in files.items():
        (src/k).parent.mkdir(parents=True,exist_ok=True);(src/k).write_text(v)
    for s in ('package.sh','package_windows.sh'):shutil.copy(here/s,src/s)
    env=dict(os.environ,OUT=str(out))
    subprocess.run(['sh',str(src/'package.sh')],check=True,env=env,capture_output=True)
    names=set(zipfile.ZipFile(out/f'LumenDesk_{ver}.zip').namelist())
    for k in ('main.py','new_module.py','Look.cube','theme.qss','recipes/warm.json','native/extra.inc',
              'bin/liblumencore.so','package.sh','VERSION'):
        assert 'CoreDesk/'+k in names,k
    assert not any(x in n for n in names for x in ('_private','build/','.venv','photo.png','__pycache__')),names

    subprocess.run(['sh',str(src/'package_windows.sh')],check=True,env=env,capture_output=True)
    z=zipfile.ZipFile(out/f'LumenDesk_{ver}_windows.zip');w=set(z.namelist())
    root=f'LumenDesk_{ver}_windows/'
    assert {root+'run.bat',root+'WINDOWS.txt',root+'main.py'}<=w
    assert root+'bin/liblumencore.so' not in w and not any(n.endswith('.sh') for n in w)
    bat=z.read(root+'run.bat')
    assert b'\r\n' in bat and b'main.py' in bat
    assert b'python314._pth' in z.read(root+'WINDOWS.txt')

    (t/'outside.py').write_text('secret');(src/'leak.py').symlink_to(t/'outside.py')
    r=subprocess.run(['sh',str(src/'package.sh')],env=env,capture_output=True,text=True)
    assert r.returncode!=0 and 'outside' in r.stderr,r.stderr
print(f'PASS packaging {ver}: glob allowlist, private and outside links refused, Windows zip, desktop entry and icon')
