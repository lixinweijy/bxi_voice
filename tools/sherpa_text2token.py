#!/usr/bin/env python3
"""
Lightweight text2token helper for sherpa-onnx keyword files.

It intentionally avoids importing sherpa_onnx.__init__, so it does not require
the compiled Python extension or the sherpa-onnx-cli console script.
"""

import argparse
import re
import sys
from pathlib import Path


CJK_RE = re.compile(r"^[\u4e00-\u9fff]+$")
CJK_SPLIT_RE = re.compile(r"([\u4e00-\u9fff])")


def read_tokens(path):
    token_to_id = {}
    with open(path, "r", encoding="utf-8") as f:
        for line_no, line in enumerate(f, 1):
            parts = line.strip().split()
            if not parts:
                continue
            if len(parts) != 2:
                raise ValueError(f"{path}:{line_no}: expected '<token> <id>'")
            token, token_id = parts
            if token in token_to_id:
                raise ValueError(f"{path}:{line_no}: duplicate token {token}")
            token_to_id[token] = int(token_id)
    return token_to_id


def read_phone_lexicon(path):
    table = {}
    with open(path, "r", encoding="utf-8") as f:
        for line_no, line in enumerate(f, 1):
            parts = line.strip().split()
            if not parts:
                continue
            if len(parts) < 2:
                raise ValueError(f"{path}:{line_no}: expected '<word> <phone...>'")
            table[parts[0]] = parts[1:]
    return table


def read_pinyin_overrides(path):
    table = {}
    if not path or not Path(path).is_file():
        return table
    with open(path, "r", encoding="utf-8") as f:
        for line_no, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < 2:
                raise ValueError(f"{path}:{line_no}: expected '<text> <token...>'")
            table[parts[0]] = parts[1:]
    return table


def make_pinyin_converter(pinyin_overrides):
    try:
        from pypinyin import pinyin
        from pypinyin.contrib.tone_convert import to_finals_tone, to_initials
    except ImportError:
        pinyin = None
        to_finals_tone = None
        to_initials = None

    def convert(text, out_type):
        if text in pinyin_overrides:
            return list(pinyin_overrides[text])

        if pinyin is None:
            result = []
            for ch in text:
                if ch not in pinyin_overrides:
                    raise RuntimeError(
                        "缺少 pypinyin，且 pinyin_overrides 中没有字符 "
                        f"{ch!r}。请安装 pypinyin，或把该字加入覆盖表。"
                    )
                result.extend(pinyin_overrides[ch])
            return result

        values = [x[0] for x in pinyin(text)]
        if out_type == "fpinyin":
            return values

        result = []
        for value in values:
            initial = to_initials(value, strict=False)
            final = to_finals_tone(value, strict=False)
            if not initial and not final:
                result.append(value)
            else:
                if initial:
                    result.append(initial)
                if final:
                    result.append(final)
        return result

    return convert


def bpe_encode(texts, bpe_model):
    try:
        import sentencepiece as spm
    except ImportError as e:
        raise RuntimeError(
            "tokens-type 使用 bpe 时需要 sentencepiece，请先安装 sentencepiece"
        ) from e

    sp = spm.SentencePieceProcessor()
    sp.load(str(bpe_model))
    return sp.encode(texts, out_type=str)


def split_text_and_extra(line):
    text = []
    extra = []
    for token in line.strip().split():
        if token.startswith(":") or token.startswith("#") or token.startswith("@"):
            extra.append(token)
        else:
            text.append(token)
    return " ".join(text), extra


def encode_text(text, tokens_type, phone_table, pinyin_convert, bpe_model=None):
    if tokens_type == "cjkchar":
        return list("".join(text.split()))

    if tokens_type in ("ppinyin", "fpinyin"):
        return pinyin_convert(text, tokens_type)

    if tokens_type == "phone+ppinyin":
        result = []
        for word in text.strip().split():
            if word in phone_table:
                result.extend(phone_table[word])
            elif CJK_RE.fullmatch(word):
                result.extend(pinyin_convert(word, "ppinyin"))
            else:
                raise ValueError(
                    f"Word {word} not in lexicon and it is not a CJK phrase"
                )
        return result

    if tokens_type == "bpe":
        return bpe_encode([text], bpe_model)[0]

    if tokens_type == "cjkchar+bpe":
        pieces = []
        for item in CJK_SPLIT_RE.split(text):
            if not item.strip():
                continue
            if CJK_RE.fullmatch(item):
                pieces.append(item)
            else:
                pieces.extend(bpe_encode([item], bpe_model)[0])
        return pieces

    raise ValueError(f"unsupported tokens-type: {tokens_type}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input", nargs="?")
    parser.add_argument("output", nargs="?")
    parser.add_argument("--text", dest="text")
    parser.add_argument("--output", dest="output_option")
    parser.add_argument("--tokens", required=True)
    parser.add_argument(
        "--tokens-type",
        required=True,
        choices=["cjkchar", "bpe", "cjkchar+bpe", "fpinyin", "ppinyin", "phone+ppinyin"],
    )
    parser.add_argument("--bpe-model")
    parser.add_argument("--lexicon")
    parser.add_argument(
        "--pinyin-overrides",
        default="models/kws/pinyin_overrides.txt",
        help="可选覆盖表，每行格式为 '<中文> <token...>'",
    )
    args = parser.parse_args()

    input_path = args.text or args.input
    output_path = args.output_option or args.output
    if not input_path or not output_path:
        parser.error("需要提供 input/output，或 --text/--output")

    tokens = read_tokens(args.tokens)
    phone_table = {}
    if args.tokens_type == "phone+ppinyin":
        if not args.lexicon:
            parser.error("phone+ppinyin 需要 --lexicon")
        phone_table = read_phone_lexicon(args.lexicon)

    if "bpe" in args.tokens_type and not args.bpe_model:
        parser.error(f"{args.tokens_type} 需要 --bpe-model")

    pinyin_convert = make_pinyin_converter(
        read_pinyin_overrides(args.pinyin_overrides)
    )

    output_lines = []
    with open(input_path, "r", encoding="utf-8") as f:
        for line_no, line in enumerate(f, 1):
            if not line.strip():
                continue
            text, extra = split_text_and_extra(line)
            try:
                encoded = encode_text(
                    text, args.tokens_type, phone_table, pinyin_convert, args.bpe_model
                )
            except Exception as e:
                print(f"{input_path}:{line_no}: 跳过: {e}", file=sys.stderr)
                continue

            missing = [token for token in encoded if token not in tokens]
            if missing:
                print(
                    f"{input_path}:{line_no}: 跳过: tokens.txt 缺少 {missing}",
                    file=sys.stderr,
                )
                continue
            output_lines.append(" ".join(encoded + extra))

    with open(output_path, "w", encoding="utf-8") as f:
        for line in output_lines:
            f.write(line + "\n")


if __name__ == "__main__":
    main()
