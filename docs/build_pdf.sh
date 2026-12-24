#!/usr/bin/env bash
# Build the PDF documents from Markdown:
#   - docs/TLA-VM_Setun-Stream_Architecture_Design.pdf
#   - docs/TJS_Math50_Test_Report.pdf
# Requires: python3 (lxml), pandoc, LibreOffice (soffice), Noto CJK fonts.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
TMP="$(mktemp -d /tmp/tjs_pdf_build.XXXXXX)"
if [ "${TJS_KEEP_TMP:-0}" != "1" ]; then
  trap 'rm -rf "$TMP"' EXIT
fi

python3 - "$HERE" "$TMP" "$ROOT" <<'PY'
import json
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path
from lxml import etree

HERE = Path(sys.argv[1])
TMP = Path(sys.argv[2])
ROOT = Path(sys.argv[3])
W = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
M = "http://schemas.openxmlformats.org/officeDocument/2006/math"
NS = {"w": W}
TEXT_WIDTH = 9026  # twips: A4 11906 - 2 * 1440 margins

def q(tag):
    return f"{{{W}}}{tag}"

PAGE_BREAK = '\n```{=openxml}\n<w:p><w:r><w:br w:type="page"/></w:r></w:p>\n```\n\n'


MATH_INLINE_RE = re.compile(r"(?<!\\)\$([^$\n]+)\$")

def table_math_to_plain(md_text):
    """Convert LaTeX math inside pipe-table cells to plain Unicode text.

    LibreOffice renders OMML math in tables at a fixed size independent of the
    table font size, which causes clipping in dense tables. Converting table
    cell formulas to plain text keeps them scalable and wrappable.
    """
    lines = md_text.splitlines()
    in_code = False
    snippets = []
    for line in lines:
        if line.strip().startswith("```"):
            in_code = not in_code
            continue
        if not in_code and line.strip().startswith("|") and line.strip().endswith("|"):
            snippets.extend(m.group(1) for m in MATH_INLINE_RE.finditer(line))
    uniq = list(dict.fromkeys(snippets))
    if not uniq:
        return md_text
    inp = "\n\n".join("$" + s + "$" for s in uniq)
    proc = subprocess.run(["pandoc", "-f", "markdown", "-t", "plain", "--wrap=none"],
                          input=inp, text=True, capture_output=True, check=True)
    outs = proc.stdout.strip("\n").split("\n\n")
    mapping = {}
    for s, t in zip(uniq, outs):
        if t.startswith("$") and t.endswith("$"):
            t = t[1:-1]
        t = re.sub(r"([_^])\((\w)\)", r"\1\2", t)
        # An unescaped "|" would end the table cell and drop the rest of the definition
        t = t.replace("*", "\\*").replace("_", "\\_").replace("|", "\\|")
        mapping[s] = t
    out_lines = []
    in_code = False
    for line in lines:
        if line.strip().startswith("```"):
            in_code = not in_code
            out_lines.append(line)
            continue
        if not in_code and line.strip().startswith("|") and line.strip().endswith("|"):
            line = MATH_INLINE_RE.sub(lambda m: mapping.get(m.group(1), m.group(0)), line)
        out_lines.append(line)
    return "\n".join(out_lines)

def make_ref_docx(out_path, title_half_points):
    ref_in = TMP / "ref_default.docx"
    with open(ref_in, "wb") as f:
        subprocess.run(["pandoc", "--print-default-data-file", "reference.docx"],
                       stdout=f, check=True)
    toc_style = (
        '<w:style w:type="paragraph" w:customStyle="1" w:styleId="TOC">'
        '<w:name w:val="TOC"/><w:basedOn w:val="Normal"/>'
        '<w:pPr><w:spacing w:before="0" w:after="0" w:line="240" w:lineRule="auto"/></w:pPr>'
        '<w:rPr><w:sz w:val="20"/><w:szCs w:val="20"/></w:rPr>'
        '</w:style>\n'
    )
    for s in (12, 13, 14, 15, 16, 17):
        toc_style += (
            f'<w:style w:type="paragraph" w:customStyle="1" w:styleId="TableText{s}">'
            f'<w:name w:val="TableText{s}"/><w:basedOn w:val="Compact"/>'
            '<w:pPr><w:spacing w:before="20" w:after="20" w:line="240" w:lineRule="auto"/></w:pPr>'
            f'<w:rPr><w:sz w:val="{s}"/><w:szCs w:val="{s}"/></w:rPr></w:style>\n'
        )
    with zipfile.ZipFile(ref_in) as zin, zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            data = zin.read(item.filename)
            if item.filename == "word/styles.xml":
                x = data.decode("utf-8")
                x = x.replace('w:eastAsia="en-US"', 'w:eastAsia="ja-JP"')
                x = x.replace('<w:sz w:val="24" />', '<w:sz w:val="22" />', 1)
                x = x.replace('<w:spacing w:after="200" />',
                              '<w:spacing w:after="120" w:line="300" w:lineRule="auto" />', 1)
                x = x.replace('<w:sz w:val="56" />', f'<w:sz w:val="{title_half_points}" />')
                x = x.replace('<w:szCs w:val="56" />', f'<w:szCs w:val="{title_half_points}" />')
                x = x.replace('</w:styles>', toc_style + '</w:styles>')
                data = x.encode("utf-8")
            elif item.filename == "word/theme/theme1.xml":
                x = data.decode("utf-8")
                x = x.replace("Aptos Display", "Noto Sans CJK JP").replace("Aptos", "Noto Serif CJK JP")
                x = x.replace("游ゴシック Light", "Noto Sans CJK JP")
                x = re.sub(r'<a:ea typeface=""/>', '<a:ea typeface="Noto Serif CJK JP"/>', x)
                data = x.encode("utf-8")
            elif item.filename == "word/document.xml":
                x = data.decode("utf-8")
                sect = ('<w:sectPr><w:pgSz w:w="11906" w:h="16838"/>'
                        '<w:pgMar w:top="1440" w:right="1440" w:bottom="1440" w:left="1440" '
                        'w:header="720" w:footer="720" w:gutter="0"/></w:sectPr>')
                x = x.replace("<w:sectPr />", sect)
                data = x.encode("utf-8")
            zout.writestr(item, data)

def keep_with_next(para):
    pPr = para.find("w:pPr", NS)
    if pPr is None:
        pPr = etree.Element(q("pPr"))
        para.insert(0, pPr)
    if pPr.find("w:keepNext", NS) is None:
        pPr.insert(0 if pPr.find("w:pStyle", NS) is None else 1, etree.Element(q("keepNext")))

def postprocess_tables(docx_path, width_weights, table_sizes, keep_together=()):
    """Set widths and font sizes. Tables in keep_together stay on one page; others keep their first rows with the heading."""
    tmp_path = docx_path.with_suffix(".docx.tmp")
    with zipfile.ZipFile(docx_path) as zin:
        items = [(item, zin.read(item.filename)) for item in zin.infolist()]
    out_items = []
    for item, data in items:
        if item.filename == "word/document.xml":
            root = etree.fromstring(data)
            for para in root.iterfind(".//w:body/w:p", NS):  # So does one above a text
                runs = para.findall("w:r", NS)
                if runs and all(r.find("w:rPr/w:b", NS) is not None for r in runs):
                    keep_with_next(para)
            for table_idx, tbl in enumerate(root.iter(q("tbl")), 1):
                tblPr = tbl.find("w:tblPr", NS)
                if tblPr is None:
                    tblPr = etree.Element(q("tblPr"))
                    tbl.insert(0, tblPr)
                tblW = tblPr.find("w:tblW", NS)
                if tblW is None:
                    tblW = etree.SubElement(tblPr, q("tblW"))
                tblW.set(q("w"), str(TEXT_WIDTH))
                tblW.set(q("type"), "dxa")
                layout = tblPr.find("w:tblLayout", NS)
                if layout is None:
                    layout = etree.SubElement(tblPr, q("tblLayout"))
                layout.set(q("type"), "fixed")
                cellmar = tblPr.find("w:tblCellMar", NS)
                if cellmar is None:
                    cellmar = etree.SubElement(tblPr, q("tblCellMar"))
                for side, val in (("top", "30"), ("left", "60"), ("bottom", "30"), ("right", "60")):
                    e = cellmar.find(f"w:{side}", NS)
                    if e is None:
                        e = etree.SubElement(cellmar, q(side))
                    e.set(q("w"), val)
                    e.set(q("type"), "dxa")
                grid = tbl.find("w:tblGrid", NS)
                if grid is None:
                    continue
                cols = grid.findall("w:gridCol", NS)
                n = len(cols)
                if n == 0:
                    continue
                weights = width_weights.get(table_idx)
                if not weights or len(weights) != n:
                    weights = [1] * n
                total_w = sum(weights)
                widths = [TEXT_WIDTH * w // total_w for w in weights]
                widths[-1] += TEXT_WIDTH - sum(widths)
                for col, width in zip(cols, widths):
                    col.set(q("w"), str(width))
                cell_sz = table_sizes.get(table_idx, 17)
                rows = tbl.findall("w:tr", NS)
                heading = tbl.getprevious()  # A bold line above the table stays with it
                if heading is not None and heading.tag == q("p"):
                    keep_with_next(heading)
                for row_idx, tr in enumerate(rows):
                    trPr = tr.find("w:trPr", NS)
                    if trPr is None:
                        trPr = etree.Element(q("trPr"))
                        tr.insert(0, trPr)
                    if trPr.find("w:cantSplit", NS) is None:
                        trPr.append(etree.Element(q("cantSplit")))
                    for idx, tc in enumerate(tr.findall("w:tc", NS)):
                        tcPr = tc.find("w:tcPr", NS)
                        if tcPr is None:
                            tcPr = etree.Element(q("tcPr"))
                            tc.insert(0, tcPr)
                        tcW = tcPr.find("w:tcW", NS)
                        if tcW is None:
                            tcW = etree.SubElement(tcPr, q("tcW"))
                        tcW.set(q("w"), str(widths[min(idx, n - 1)]))
                        tcW.set(q("type"), "dxa")
                        for para in tc.findall("w:p", NS):
                            pPr = para.find("w:pPr", NS)
                            if pPr is None:
                                pPr = etree.Element(q("pPr"))
                                para.insert(0, pPr)
                            pStyle = pPr.find("w:pStyle", NS)
                            if pStyle is None:
                                pStyle = etree.Element(q("pStyle"))
                                pPr.insert(0, pStyle)
                            pStyle.set(q("val"), f"TableText{cell_sz}")
                            if row_idx < (len(rows) - 1 if table_idx in keep_together else min(3, len(rows) - 1)):
                                pStyle.addnext(etree.Element(q("keepNext")))
                        for r in tc.iter(q("r")):
                            rPr = r.find("w:rPr", NS)
                            if rPr is None:
                                rPr = etree.Element(q("rPr"))
                                r.insert(0, rPr)
                            sz = rPr.find("w:sz", NS)
                            if sz is None:
                                sz = etree.SubElement(rPr, q("sz"))
                            sz.set(q("val"), str(cell_sz))
                            szCs = rPr.find("w:szCs", NS)
                            if szCs is None:
                                szCs = etree.SubElement(rPr, q("szCs"))
                            szCs.set(q("val"), str(cell_sz))
                        # OMML math runs in tables carry their own w:rPr under m:r
                        for mr in tc.iter(f"{{{M}}}r"):
                            rPr = mr.find("w:rPr", NS)
                            if rPr is None:
                                rPr = etree.Element(q("rPr"))
                                m_rPr = mr.find(f"{{{M}}}rPr")
                                if m_rPr is not None:
                                    mr.insert(list(mr).index(m_rPr) + 1, rPr)
                                else:
                                    mr.insert(0, rPr)
                            sz = rPr.find("w:sz", NS)
                            if sz is None:
                                sz = etree.SubElement(rPr, q("sz"))
                            sz.set(q("val"), str(cell_sz))
                            szCs = rPr.find("w:szCs", NS)
                            if szCs is None:
                                szCs = etree.SubElement(rPr, q("szCs"))
                            szCs.set(q("val"), str(cell_sz))
            data = etree.tostring(root, xml_declaration=True, encoding="UTF-8", standalone=True)
        out_items.append((item, data))
    with zipfile.ZipFile(tmp_path, "w", zipfile.ZIP_DEFLATED) as zout:
        for item, data in out_items:
            zout.writestr(item, data)
    tmp_path.replace(docx_path)

def run_pandoc(md_path, docx_path, ref_docx, resource_paths):
    cmd = [
        "pandoc", str(md_path), "-f", "markdown", "-t", "docx",
        "--shift-heading-level-by=-1",
        f"--reference-doc={ref_docx}",
        f"--resource-path={resource_paths}",
        "-o", str(docx_path),
    ]
    subprocess.run(cmd, check=True)

def build_design_pdf():
    src = HERE / "TLA-VM_Setun-Stream_Architecture_Design.md"
    text = src.read_text(encoding="utf-8")
    # Defensive repair for control characters accidentally introduced into TeX macros
    text = text.replace("\f", "\\f").replace("\t", "\\t")
    lines = text.splitlines()
    if lines and lines[0].startswith("# "):
        i = 0
        while i < len(lines) and lines[i].strip() != "---":
            i += 1
        if i < len(lines):
            lines = lines[i + 1:]
            while lines and not lines[0].strip():
                lines.pop(0)
    body = "\n".join(lines)

    toc = ["## 目次", "", '::: {custom-style="TOC"}', ""]
    current = []
    for line in lines:
        if line.startswith("## "):
            if current:
                toc.append("\\\n".join(current))
                toc.append("")
                current = []
            current.append("**" + line[3:].strip() + "**")
        elif line.startswith("### "):
            current.append("　" + line[4:].strip())
    if current:
        toc.append("\\\n".join(current))
    toc.extend(["", ":::", ""])

    fig1 = ('![図 1：反復計算における分母成長の代表的な 4 パターン（計算）]'
            '(docs/tjs_growth_4classes.png){width=6.2in}\n\n')
    anchor1 = "### 2. 桁数を制限したときの"
    if anchor1 in body:
        body = body.replace(anchor1, fig1 + anchor1, 1)
    fig2 = ('![図 2：1 実数の最大サイズと、誤差が 0.01 を超えるまでの歩数（計算）]'
            '(docs/tjs_chaos_tradeoff.png){width=6.2in}\n\n')
    anchor2 = "#### 結果の読み方"
    if anchor2 in body:
        body = body.replace(anchor2, fig2 + anchor2, 1)

    body = re.sub(r"(?m)^(## 第[2-5]部)", PAGE_BREAK + r"\1", body)
    yaml_header = (
        "---\n"
        'title: "TLA-VM（Setun-Stream アーキテクチャ）設計仕様書"\n'
        'subtitle: "— 平衡三進法・3値論理代数（TLA）・単一ガウス有理数に基づく仮想マシン概念設計およびMCU/FPGAハイブリッド実装設計 —"\n'
        'date: "TJS Project　ISA v0.7 / Theory v1.1"\n'
        "lang: ja-JP\n"
        "---\n\n"
    )
    body = table_math_to_plain(body)
    md = TMP / "design.md"
    md.write_text(yaml_header + "\n".join(toc) + PAGE_BREAK + body + "\n", encoding="utf-8")
    ref = TMP / "ref_design.docx"
    make_ref_docx(ref, 36)
    docx = TMP / "design.docx"
    run_pandoc(md, docx, ref, f"{ROOT}:{HERE}")
    widths = {
        1: [16, 14, 35, 35],
        2: [10, 10, 48, 32],
        3: [13, 20, 67],
        4: [14, 19, 13, 54],
        5: [10, 20, 7, 8, 55],
        6: [22, 36, 42],
        7: [12, 20, 68],
        8: [22, 30, 48],
        **{i: [9, 16, 12, 16, 33, 6, 8] for i in range(9, 22)},  # ISA v0.6
        22: [10, 18, 14, 29, 29],
        23: [19, 23, 35, 23],
        24: [8, 42, 50],
        25: [20, 34, 38, 8],                                     # ISA v0.7
        26: [32, 52, 16],
        27: [16, 12, 72],
        28: [20, 80],                                            # Software bignum
        29: [34, 34, 16, 16],
        **{i: [18, 18, 8, 24, 16, 16] for i in range(30, 43)},   # Clock table
        43: [18, 30, 20, 32],
        44: [14, 34, 30, 22],
        45: [24, 20, 14, 14, 14, 14],
    }
    sizes = {2: 16, 45: 16, **{i: 16 for i in range(9, 22)}}
    postprocess_tables(docx, widths, sizes, keep_together={4, 27, 28, 29, 45})
    return docx, HERE / "TLA-VM_Setun-Stream_Architecture_Design.pdf"

def build_test_report_pdf():
    src = HERE / "TJS_Math50_Test_Report.md"
    lines = src.read_text(encoding="utf-8").splitlines()
    title = lines[0][2:].strip()
    meta_end = lines.index("---")
    meta = [line.strip() for line in lines[1:meta_end] if line.strip()]
    body = "\n".join(lines[meta_end + 1:])
    body = re.sub(r"(?m)^(## [456]\. )", PAGE_BREAK + r"\1", body)
    yaml_header = (
        "---\n"
        f"title: {json.dumps(title, ensure_ascii=False)}\n"
        "lang: ja-JP\n"
        "---\n\n"
    )
    md = TMP / "test_report.md"
    md.write_text(yaml_header + "\\\n".join(meta) + "\n\n" + body + "\n", encoding="utf-8")
    ref = TMP / "ref_test_report.docx"
    make_ref_docx(ref, 32)
    docx = TMP / "test_report.docx"
    run_pandoc(md, docx, ref, f"{ROOT}:{HERE}")
    widths = {
        1: [7, 34, 12, 12, 35],
        2: [18, 82],
        3: [40, 20, 15, 15, 10],
        4: [40, 30, 30],
        5: [28, 12, 9, 10, 9, 12, 12, 8],
        6: [75, 25],
        7: [6, 14, 32, 30, 18],
        8: [6, 14, 8, 7, 35, 23, 7],
        9: [6, 19, 11, 7, 7, 6, 19, 11, 7, 7],
        10: [9, 25, 15, 18, 16, 17],
    }
    sizes = {1: 16, 3: 15, 4: 14, 5: 14, 7: 15, 8: 15, 9: 14}
    postprocess_tables(docx, widths, sizes, keep_together={9, 10})
    return docx, HERE / "TJS_Math50_Test_Report.pdf"

jobs = [build_design_pdf(), build_test_report_pdf()]
soffice_cmd = [
    "soffice", "--headless",
    f"-env:UserInstallation=file://{TMP}/lo_profile",
    "--convert-to", "pdf", "--outdir", str(TMP),
] + [str(docx) for docx, _ in jobs]
subprocess.run(soffice_cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for docx, out_pdf in jobs:
    shutil.copyfile(TMP / (docx.stem + ".pdf"), out_pdf)
    print(f"Built {out_pdf}")
PY
