# Project Report

LaTeX source of our project report for this course.

| File | Content |
|---|---|
| `main.tex` | Packages, cover sheet, order of the sections |
| `team.tex` | Project name, semester, team members |
| `sections/` | One file per section |
| `figures/` | Images and TikZ diagrams |
| `references.bib` | Sources, cite with `\cite{key}` |

The PDF is written to `build/main.pdf`.

## Linux (Fedora, with toolbox)

LaTeX runs in a toolbox, so nothing is installed on the host.

Set up once:

```bash
toolbox create latex
toolbox run -c latex sudo dnf install -y latexmk biber \
  texlive-scheme-medium texlive-biblatex texlive-koma-script \
  texlive-siunitx texlive-cleveref texlive-csquotes
```

Build:

```bash
cd docs/report
toolbox run -c latex latexmk
```

Remove everything again: `toolbox rm -f latex`

## Windows

Set up once (PowerShell):

```powershell
winget install MiKTeX.MiKTeX
winget install StrawberryPerl.StrawberryPerl   # latexmk needs Perl
```

Open the MiKTeX Console once and allow it to install missing packages automatically.

Build:

```powershell
cd docs/report
latexmk
```

## VS Code

Install the extension **LaTeX Workshop** (`James-Yu.latex-workshop`).
Open `main.tex` and save to build. `Ctrl+Alt+V` shows the PDF.

On Windows this works as it is. On Fedora, add this to `.vscode/settings.json`
so the extension builds inside the toolbox:

```json
"latex-workshop.latex.outDir": "%DIR%/build",
"latex-workshop.latex.tools": [{
  "name": "latexmk (toolbox)",
  "command": "toolbox",
  "args": ["run", "-c", "latex", "latexmk", "-synctex=1", "-interaction=nonstopmode",
           "-file-line-error", "-pdf", "-outdir=%OUTDIR%", "%DOC%"]
}],
"latex-workshop.latex.recipes": [{ "name": "latexmk (toolbox)", "tools": ["latexmk (toolbox)"] }]
```