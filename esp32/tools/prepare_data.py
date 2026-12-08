"""Copie l'appli web (liste FILES de sw.js) dans esp32/data pour l'image LittleFS du module.
Les fichiers texte sont compresses (gzip) : le module les sert tels quels au navigateur."""
import gzip, os, re, shutil, sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
data = os.path.join(root, 'esp32', 'data')
sw = open(os.path.join(root, 'sw.js'), encoding='utf-8').read()
files = re.findall(r"'([^']+)'", re.search(r"const FILES = \[([^\]]*)\]", sw).group(1))
files = [f for f in files if f != './'] + ['sw.js']
shutil.rmtree(data, ignore_errors=True)
total = 0
for f in files:
    src = os.path.join(root, f)
    dst = os.path.join(data, f)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    raw = open(src, 'rb').read()
    if f.endswith(('.html', '.js', '.css', '.webmanifest', '.svg', '.json')):
        dst += '.gz'
        raw = gzip.compress(raw, 9, mtime=0)
    open(dst, 'wb').write(raw)
    total += len(raw)
print(f'{len(files)} fichiers, {total // 1024} Ko dans {data}')
if total > 1_000_000:
    sys.exit("Trop gros pour la memoire du module")
