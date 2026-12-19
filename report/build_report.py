"""
build_report.py - converts report/REPORT.md into an editable Word document and (if Microsoft Word
is installed on Windows) a PDF. Only the Markdown features used in REPORT.md are supported:
headings, paragraphs, bullet/numbered lists, tables, images with captions, code blocks,
**bold**, *italic*, `code` and <!-- pagebreak -->.

Run from the project folder:  python report/build_report.py
"""
import os
import re
import subprocess
import sys

from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH, WD_BREAK
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Inches, Pt, RGBColor
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "REPORT.md")
DOCX = os.path.join(HERE, "Adaptive_Cache_Engine_Report.docx")
PDF = os.path.join(HERE, "Adaptive_Cache_Engine_Report.pdf")
MAX_W, MAX_H = 6.3, 8.0          # inches available for figures
INLINE = re.compile(r"(\*\*[^*]+\*\*|\*[^*\s][^*]*\*|`[^`]+`)")


def add_inline(paragraph, text, size=None):
    """Add text with **bold**, *italic* and `code` runs."""
    for part in INLINE.split(text):
        if not part:
            continue
        if part.startswith("**"):
            run = paragraph.add_run(part[2:-2])
            run.bold = True
        elif part.startswith("`"):
            run = paragraph.add_run(part[1:-1])
            run.font.name = "Consolas"
            run.font.size = Pt(9)
        elif part.startswith("*") and part.endswith("*"):
            run = paragraph.add_run(part[1:-1])
            run.italic = True
        else:
            run = paragraph.add_run(part)
        if size and not part.startswith("`"):
            run.font.size = Pt(size)


def add_field(paragraph, instruction):
    """Insert a Word field (PAGE, TOC ...) that Word fills in when fields are updated."""
    run = paragraph.add_run()
    for tag, text in (("begin", None), (None, instruction), ("separate", None), ("end", None)):
        if tag:
            element = OxmlElement("w:fldChar")
            element.set(qn("w:fldCharType"), tag)
        else:
            element = OxmlElement("w:instrText")
            element.set(qn("xml:space"), "preserve")
            element.text = text
        run._r.append(element)


def shade(cell_or_paragraph, color):
    properties = (cell_or_paragraph._tc.get_or_add_tcPr() if hasattr(cell_or_paragraph, "_tc")
                  else cell_or_paragraph._p.get_or_add_pPr())
    shading = OxmlElement("w:shd")
    shading.set(qn("w:val"), "clear")
    shading.set(qn("w:fill"), color)
    properties.append(shading)


def add_table(document, rows):
    cells = [[c.strip() for c in row.strip().strip("|").split("|")] for row in rows]
    cells = [r for r in cells if not all(re.fullmatch(r":?-{3,}:?", c) for c in r)]   # drop separator
    has_header = any(cells[0])
    if not has_header:
        cells = cells[1:]
    table = document.add_table(rows=len(cells), cols=len(cells[0]))
    table.style = "Table Grid"
    table.alignment = WD_TABLE_ALIGNMENT.CENTER
    # Column widths proportional to the longest text in each column (short columns stay narrow).
    longest = [max(min(len(row[c]), 40) for row in cells) for c in range(len(cells[0]))]
    weights = [max(7, n) for n in longest]
    widths = [Inches(6.5 * w / sum(weights)) for w in weights]
    table.autofit = False
    for r, row in enumerate(cells):
        for c, value in enumerate(row):
            cell = table.cell(r, c)
            cell.width = widths[c]
            cell.text = ""
            paragraph = cell.paragraphs[0]
            add_inline(paragraph, value, size=8.5)
            if r == 0 and has_header:
                shade(cell, "DCE6F5")
                for run in paragraph.runs:
                    run.bold = True
    document.add_paragraph()


def add_image(document, path, caption):
    full = os.path.normpath(os.path.join(HERE, path))
    width, height = Image.open(full).size
    w = MAX_W
    if height / width * w > MAX_H:
        w = MAX_H * width / height
    document.add_picture(full, width=Inches(w))
    document.paragraphs[-1].alignment = WD_ALIGN_PARAGRAPH.CENTER
    p = document.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    run = p.add_run(caption)
    run.italic = True
    run.font.size = Pt(9)


def setup(document):
    style = document.styles["Normal"]
    style.font.name = "Calibri"
    style.font.size = Pt(11)
    style.paragraph_format.space_after = Pt(6)
    style.paragraph_format.line_spacing = 1.15
    for name, size in (("Title", 24), ("Heading 1", 15), ("Heading 2", 12.5)):
        document.styles[name].font.size = Pt(size)
        document.styles[name].font.color.rgb = RGBColor(0x1F, 0x3A, 0x68)
    for section in document.sections:
        section.left_margin = section.right_margin = Inches(1)
        section.top_margin = section.bottom_margin = Inches(0.9)
        footer = section.footer.paragraphs[0]
        footer.alignment = WD_ALIGN_PARAGRAPH.CENTER
        add_field(footer, "PAGE")


def build():
    document = Document()
    setup(document)
    lines = open(SOURCE, encoding="utf-8").read().splitlines()
    i, first_h2 = 0, True
    while i < len(lines):
        line = lines[i]
        stripped = line.strip()
        if not stripped:
            i += 1
        elif stripped == "<!-- pagebreak -->":
            document.add_paragraph().add_run().add_break(WD_BREAK.PAGE)
            # table of contents after the cover page
            toc_title = document.add_paragraph().add_run("Table of Contents")   # not a heading,
            toc_title.bold = True                                                # so it stays out of the TOC
            toc_title.font.size = Pt(15)
            toc_title.font.color.rgb = RGBColor(0x1F, 0x3A, 0x68)
            add_field(document.add_paragraph(), 'TOC \\o "1-2" \\h \\z \\u')
            document.add_paragraph().add_run().add_break(WD_BREAK.PAGE)
            i += 1
        elif stripped.startswith("# "):
            title = document.add_paragraph(style="Title")
            title.alignment = WD_ALIGN_PARAGRAPH.CENTER
            title.add_run(stripped[2:])
            i += 1
        elif stripped.startswith("## "):
            if first_h2:                       # the cover's subtitle
                p = document.add_paragraph()
                p.alignment = WD_ALIGN_PARAGRAPH.CENTER
                run = p.add_run(stripped[3:])
                run.font.size = Pt(14)
                first_h2 = False
            else:
                document.add_heading(stripped[3:], level=1)
            i += 1
        elif stripped.startswith("### "):
            document.add_heading(stripped[4:], level=2)
            i += 1
        elif stripped.startswith("!["):
            caption, path = re.match(r"!\[(.*)\]\((.*)\)", stripped).groups()
            add_image(document, path, caption)
            i += 1
        elif stripped.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].strip().startswith("|"):
                rows.append(lines[i])
                i += 1
            add_table(document, rows)
        elif stripped.startswith("```"):
            i += 1
            code = []
            while not lines[i].strip().startswith("```"):
                code.append(lines[i])
                i += 1
            i += 1
            p = document.add_paragraph()
            shade(p, "F2F4F7")
            run = p.add_run("\n".join(code))
            run.font.name = "Consolas"
            run.font.size = Pt(8.5)
        elif re.match(r"^\s*([*-]|\d+\.)\s", line):
            indent = len(line) - len(line.lstrip())
            numbered = re.match(r"^\s*\d+\.\s", line) is not None
            text = re.sub(r"^\s*([*-]|\d+\.)\s+", "", line)
            i += 1
            while i < len(lines) and lines[i].strip() and not re.match(r"^\s*([*-]|\d+\.)\s", lines[i]) \
                    and not lines[i].strip().startswith(("|", "```", "!")) and lines[i].startswith(" "):
                text += " " + lines[i].strip()
                i += 1
            style = "List Number" if numbered else "List Bullet"
            if indent >= 2:
                style += " 2"
            add_inline(document.add_paragraph(style=style), text)
        else:
            text = stripped
            i += 1
            while i < len(lines) and lines[i].strip() and not re.match(r"^\s*([*-]|\d+\.)\s|^\s*[#|!`<]", lines[i]):
                text += " " + lines[i].strip()
                i += 1
            p = document.add_paragraph()
            if text.startswith("**") and text.endswith("**") and len(lines) and i < 12:
                p.alignment = WD_ALIGN_PARAGRAPH.CENTER       # cover-page lines
            add_inline(p, text)
    document.save(DOCX)
    print("wrote", DOCX)


def to_pdf():
    """Use Microsoft Word (if installed) to refresh the TOC/page numbers and export a PDF."""
    if sys.platform != "win32":
        print("PDF export skipped (needs Microsoft Word on Windows)")
        return
    script = f"""
$word = New-Object -ComObject Word.Application
$word.Visible = $false
$doc = $word.Documents.Open('{DOCX}')
$doc.TablesOfContents | ForEach-Object {{ $_.Update() }}
$doc.Fields.Update() | Out-Null
$doc.Save()
$doc.SaveAs2('{PDF}', 17)
$pages = $doc.ComputeStatistics(2)
$doc.Close()
if ($word.Documents.Count -eq 0) {{ $word.Quit() }}
Write-Output "pages: $pages"
"""
    result = subprocess.run(["powershell", "-NoProfile", "-Command", script], capture_output=True, text=True)
    print(result.stdout.strip() or result.stderr.strip())
    if os.path.exists(PDF):
        print("wrote", PDF)


if __name__ == "__main__":
    build()
    to_pdf()
