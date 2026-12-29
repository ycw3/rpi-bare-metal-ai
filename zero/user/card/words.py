# Which words does a file have most often? Run this with "micropython words.py readme.txt", or
# with a larger file: "micropython words.py lua/lparser.c".

import sys


def count_words(path):
    counts = {}
    with open(path) as file:
        for line in file:
            # Everything that isn't a letter separates words.
            text = "".join(c.lower() if c.isalpha() else " " for c in line)
            for word in text.split():
                counts[word] = counts.get(word, 0) + 1
    return counts


if len(sys.argv) != 2:
    print("usage: micropython words.py <file>")
    sys.exit(1)

counts = count_words(sys.argv[1])
most = sorted(counts.items(), key=lambda item: (-item[1], item[0]))[:10]
for word, count in most:
    print(f"{count:5}  {word}")
print(f"{sum(counts.values())} words, {len(counts)} different ones")
