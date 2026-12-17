def add(a, b):
    total = a + b
    return total


def main():
    items = [1, 2, 3]
    data = {"k": "v", "n": 7}
    s = 0
    for i in items:
        s = add(s, i)
    print("done", s)
    return s


if __name__ == "__main__":
    main()
