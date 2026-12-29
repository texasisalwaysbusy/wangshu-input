"""CPU transducer diagnostics. Input comes only from an approved replay caller.

The caller supplies encoder matrices and the normal joint logits adapter.
Trace every candidate as a flattened (parent, symbol) index. The first K
edges enter the truncated search; the rest are observations, not expanded
paths. The adapter has to match the existing decoder controls independently.
References must remain separate until after recording the trace.
"""
from collections import Counter
import re
import unicodedata


def append_symbol(sequence, symbol):
    # The pinned bilingual model uses 0 for blank and 2 for unknown.
    return sequence if symbol in (0, 2) else sequence + (symbol,)


def beam_trace(model, encoded, np, width=4, observe=32, keep_edges=True):
    """Reproduce a modified beam and keep non-selected competitors for audit."""
    symbols = len(model.tokens)
    if not 1 <= width <= observe < symbols:
        raise ValueError("Invalid survivor or observation width")
    paths = {(): 0.0}
    trace = []
    ties = []
    for step, frame in enumerate(encoded):
        before = tuple(paths)
        scores = model.next_edges(frame, paths)
        if scores.shape != (len(before), symbols) or not np.isfinite(scores).all():
            raise ValueError("Invalid joint scores")
        flat = scores.ravel()
        # Include the full boundary tie, then truncate by flattened index.
        threshold = np.partition(flat, -observe)[-observe]
        indices = np.flatnonzero(flat >= threshold)
        indices = indices[np.lexsort((indices, -flat[indices]))]
        if width < len(indices) and flat[indices[width - 1]] == flat[indices[width]]:
            ties.append(step)
        if keep_edges:
            trace.append(indices[:observe].tolist())
        paths = {}
        for edge in indices[:width]:
            parent, symbol = divmod(int(edge), symbols)
            seq = append_symbol(before[parent], symbol)
            if seq in paths:
                mass = np.logaddexp(paths[seq], flat[edge])
                paths[seq] = float(np.float32(mass))
            else:
                paths[seq] = float(flat[edge])
    if not len(encoded):
        raise ValueError("No frames")
    # Two initial context symbols are counted by the length normalizer.
    ranked = sorted(paths, key=lambda ids: (-paths[ids] / (len(ids) + 2), ids))
    return {
        "width": width,
        "observe": observe,
        "symbols": symbols,
        "frames": len(encoded),
        "ties": ties,
        "terminal": [
            {"ids": list(seq), "raw": model.text(seq), "logp": paths[seq]}
            for seq in ranked
        ],
        "edges": trace,
    }


def words(text):
    return Counter(re.findall("[a-z]+", unicodedata.normalize("NFKC", text).lower()))


def trace_words(trace, tokens):
    """Record maximum word occurrences on a single path, never stitched text.

    An English suffix without an observed boundary is tentative. It could
    still grow, as 'to' may become 'today'. Count a survivor as complete only
    when a later separator has been observed or it reaches a terminal path.
    The edge rank observes competition for this frame, not a word score.
    """
    width, observe = trace["width"], trace["observe"]
    if len(tokens) != trace["symbols"] or len(trace["edges"]) != trace["frames"]:
        raise ValueError("Mismatched tokens or trace size")
    vocab = [unicodedata.normalize("NFKC", s.replace("▁", " ")).lower() for s in tokens]
    maxima = {k: Counter() for k in ("terminal", "survived", "pruned", "tentative")}
    examples = {k: {} for k in maxima}
    paths = {(): ""}
    for frame, indices in enumerate(trace["edges"]):
        if len(indices) != observe or len(set(indices)) != observe:
            raise ValueError("Invalid observed edges")
        before = tuple(paths)
        if any(not 0 <= i < len(before) * len(tokens) for i in indices):
            raise ValueError("Edge outside current beam")
        after = {}
        for rank, edge in enumerate(indices, 1):
            parent, symbol = divmod(edge, len(tokens))
            seq = append_symbol(before[parent], symbol)
            text = paths[before[parent]]
            if symbol not in (0, 2):
                text += vocab[symbol]
            if rank <= width:
                after[seq] = text
            # An unchanged sequence cannot add a new observed word.
            if symbol in (0, 2):
                continue
            counts = Counter()
            for item in re.finditer("[a-z]+", text):
                word = item.group()
                counts[word] += 1
                if item.end() == len(text):
                    phase = "tentative"
                elif rank <= width:
                    phase = "survived"
                else:
                    phase = "pruned"
                if counts[word] > maxima[phase][word]:
                    maxima[phase][word] = counts[word]
                    examples[phase][word] = [frame, rank]
        paths = after
    terminal = trace["terminal"]
    if len(terminal) != len(paths) or {tuple(p["ids"]) for p in terminal} != set(paths):
        raise ValueError("Terminal token history could not be reconstructed")
    for rank, row in enumerate(terminal, 1):
        rendered = words(row["raw"])
        if rendered != words(paths[tuple(row["ids"])]):
            raise ValueError("Token and transcript word boundaries disagree")
        for word, n in rendered.items():
            if n > maxima["terminal"][word]:
                maxima["terminal"][word] = n
                examples["terminal"][word] = [trace["frames"] - 1, rank]
    return maxima, examples
