"""Cross-check `std.xml` against Python's `xml.etree`: the same document must
produce the same tree, and our serialisation must parse back to it."""
import subprocess
import sys
import xml.etree.ElementTree as ET

OSKEL, SCRIPT = sys.argv[1], sys.argv[2]

DOCUMENT = (
    '<?xml version="1.0" encoding="UTF-8"?>'
    '<catalog version="2">'
    '<book id="b1" lang="es"><title>Cien años</title>'
    '<price currency="EUR">19,90 &amp; taxes</price><empty/></book>'
    '<book id="b2"><title>Second &lt;one&gt;</title><tags><tag>a</tag><tag>b</tag></tags></book>'
    '</catalog>'
)


def expected_dump():
    root = ET.fromstring(DOCUMENT)
    lines = []

    def walk(node):
        attrs = ",".join("%s=%s" % (k, v) for k, v in sorted(node.attrib.items()))
        text = node.text or ""
        lines.append("%s|%s|%s" % (node.tag, attrs, text))
        for child in node:
            walk(child)

    walk(root)
    return lines


completed = subprocess.run([OSKEL, SCRIPT], input=DOCUMENT.encode(),
                           capture_output=True, check=True)
out = completed.stdout.decode().splitlines()
marker = out.index("--serialized--")
dump, serialized = out[:marker], "\n".join(out[marker + 1:])

want = expected_dump()
assert dump == want, "\n".join("want %r got %r" % (w, g) for w, g in zip(want, dump) if w != g) or dump

reparsed = ET.fromstring(serialized)
original = ET.fromstring(DOCUMENT)
assert ET.tostring(reparsed) == ET.tostring(original), serialized
print("xml interop ok")
