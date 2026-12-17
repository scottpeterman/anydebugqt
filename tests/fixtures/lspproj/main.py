from helpers import greet
import json


def run():
    message = greet("peer1")
    print(message)
    return json.dumps({"m": message})


run()
