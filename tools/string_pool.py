"""Generate compact, read-only ASCII tables for the Observatory examples."""


class StringPool:
    def __init__(self):
        self.offsets = {}
        self.size = 0
        self.blocks = []

    def offset(self, text):
        if text in self.offsets:
            return self.offsets[text]
        if not text.isascii() or not text.isprintable() or '"' in text or "\\" in text:
            raise ValueError(f"invalid catalog string: {text!r}")
        n = len(text) + 1
        if n > 4096 or self.size + n > 2**32:
            raise ValueError("catalog string or pool too large")
        # C11 guarantees 4095 characters per concatenated literal, plus
        # its terminator. Keep each string wholly inside one char array.
        if not self.blocks or self.blocks[-1] + n > 4096:
            self.blocks.append(0)
        self.blocks[-1] += n
        self.offsets[text] = self.size
        self.size += n
        return self.offsets[text]

    def definition(self, tag, name):
        yield f"const struct {tag} {{"
        for i, size in enumerate(self.blocks):
            yield f"    char block{i}[{size}];"
        yield f"}} {name} = {{"
        strings = iter(self.offsets)
        for remaining in self.blocks:
            while remaining:
                text = next(strings)
                remaining -= len(text) + 1
                # Prevent trigraphs and keep digits out of the preceding
                # octal escape. The compiler supplies each block's last NUL.
                text = text.replace("?", r"\?")
                yield f'"{text}\\0"' if remaining else f'"{text}",'
        yield "};"
        yield f'_Static_assert(sizeof {name} == {self.size}, "padding in {name}");'
