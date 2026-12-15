#!/bin/bash
# Bien dich bao cao bang XeLaTeX (chay 2 lan de co muc luc).
#   ./report/build_pdf.sh
cd "$(dirname "$0")"
[ -f "$HOME/texlocal/env.sh" ] && . "$HOME/texlocal/env.sh"
for i in 1 2; do
	xelatex -interaction=nonstopmode -halt-on-error baocao.tex > build.log 2>&1 || {
		grep -n -A5 '^!' build.log | head -30
		exit 1
	}
done
grep -E 'Output written|Overfull|Underfull|Warning' build.log | sort | uniq -c | sort -rn | head -30
