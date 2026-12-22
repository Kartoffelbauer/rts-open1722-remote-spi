# Project Report

LaTeX source of the project report for Real-Time Systems.
Due: PDF by mail on January 15th, 10 to 30 pages, English.
The full requirements are in [FinalReportGuideAndDeadlines.md](../FinalReportGuideAndDeadlines.md).

## Build

LaTeX runs in a toolbox called `latex`, so nothing is installed on the host:

```bash
cd paper
toolbox run -c latex latexmk      # PDF ends up in build/main.pdf
toolbox run -c latex latexmk -c   # remove helper files
```

## Structure

| File | Content |
|---|---|
| `main.tex` | Packages, cover sheet, order of the sections |
| `team.tex` | Project name, semester, team names and matriculation numbers |
| `sections/` | One file per section; comments in each file say what goes there and which page in `docs/` to use |
| `figures/` | Images (PDF, PNG); include with `\includegraphics{name}` |
| `references.bib` | Sources; cite with `\cite{key}` |

## Writing rules

- Simple, clear English. Short sentences. Professional, but no special terms where a plain word works.
- Explain a technical term the first time it appears. Readers are IT people who don't know our topic.
- Use the terms from [GLOSSARY.md](../GLOSSARY.md) (Requester, Responder, Byte Bus, ...) and nothing else for the same thing.
- Use many pictures: diagrams, photos, screenshots.
- No build or usage instructions, and at most a few lines of code.
- Mark open work with `\todo{...}`; it shows up in red.
- Refer to sections with `\cref{sec:...}`.
