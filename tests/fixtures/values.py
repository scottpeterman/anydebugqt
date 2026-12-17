# Values worth viewing whole: command output, a long list, a nested dict.
def main():
    output = "line one\nline two\ttabbed\n" + "x" * 500 + "\ncafé ✓"
    big = list(range(400))
    device = {"host": "peer1", "nested": {"a": [1, 2, 3]}}
    return output, big, device


main()
