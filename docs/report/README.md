# Project Report

LaTeX source of our project report for this course.

| File | Content |
|---|---|
| `report.tex` | Packages, cover sheet, order of the sections |
| `team.tex` | Project name, semester, team members |
| `sections/` | One file per section |
| `figures/` | Images and TikZ diagrams |
| `references.bib` | Sources, cite with `\cite{key}` |

The PDF is written to `build/report/report.pdf` in the repository root, next to the Zephyr builds.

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
Open `report.tex` and save to build. `Ctrl+Alt+V` shows the PDF.

Add the lines below to `.vscode/settings.json` in the repository root.
The `.vscode/` folder is not in Git, so everyone has to do this once.
If the file already has settings, put the lines inside its outer `{ }` and add a comma after the setting before them.

Everyone (Windows and Linux), so the PDF ends up in `build/report/`:

```json
"latex-workshop.latex.outDir": "%WORKSPACE_FOLDER%/build/report",
```

On Fedora also add these lines, so the extension builds inside the toolbox:

```json
"latex-workshop.latex.tools": [{
  "name": "latexmk (toolbox)",
  "command": "toolbox",
  "args": ["run", "-c", "latex", "latexmk", "-synctex=1", "-interaction=nonstopmode",
           "-file-line-error", "-pdf", "-outdir=%OUTDIR%", "%DOC%"]
}],
"latex-workshop.latex.recipes": [{ "name": "latexmk (toolbox)", "tools": ["latexmk (toolbox)"] }]
```

If saving shows `Recipe terminated with fatal error: spawn latexmk ENOENT`,
the extension is running `latexmk` on the host instead of in the toolbox.
Check that the lines above are in `.vscode/settings.json`, then run **Developer: Reload Window**.
