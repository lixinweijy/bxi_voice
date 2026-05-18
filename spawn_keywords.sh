#!/bin/bash
set -euo pipefail

python3 tools/sherpa_text2token.py \
  --tokens models/kws/tokens.txt \
  --tokens-type phone+ppinyin \
  --lexicon models/kws/en.phone \
  models/kws/keywords_raw.txt models/kws/keywords.txt
