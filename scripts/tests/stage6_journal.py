"""Stage 6 serial-console journal checks."""
import re
import time


def send_record(console, unit, marker):
    # The logger is a simple unit. Retry only pre-write connection failures,
    # never a lost acknowledgement (which could duplicate the record).
    deadline = min(console.deadline, time.monotonic() + 30)
    ok = b"recorded " + unit + b": " + marker + b"\r\n"
    error = b"stage6-journal-record: "
    retry = (error + b"connect: No such file or directory\r\n",
             error + b"connect: Connection refused\r\n")
    while time.monotonic() < deadline:
        console.seen = len(console.output)
        console.type(b"/bin/stage6-journal-record " + unit + b" " + marker + b"\n")
        # A previous prompt can still be in flight. Wait for this writer's
        # response before looking for a new prompt.
        response = console.wait_for_any((ok, error), deadline - time.monotonic())
        if response != error:
            return response == ok
        start = console.seen - len(error)
        if not console.wait_for(b"\r\n", deadline - time.monotonic()):
            return False
        if console.output[start:console.seen] not in retry:
            return False
        if not console.wait_for(b"slopsh$ ", deadline - time.monotonic()):
            return False
        time.sleep(0.1)
    return False


def read_record(console, unit, marker):
    command = b"/bin/sloplog -u " + unit + b" -n 5"
    deadline = min(console.deadline, time.monotonic() + 30)
    # A history suggestion can echo the marker *after* the query starts.
    # Require sloplog's service[pid]: message, leaving the prompt to boot().
    suffix = b"]: " + marker + b"\r\n"
    entry = rb" " + re.escape(unit) + rb"\[\d+" + re.escape(suffix) + rb"\Z"
    prompt = b"slopsh$ "
    while time.monotonic() < deadline:
        start = console.seen = len(console.output)
        console.type(command + b"\n")
        found = console.wait_for_any((suffix, prompt), deadline - time.monotonic())
        response = console.output[start:console.seen]
        if found == suffix:
            return re.search(entry, response) is not None
        # The writer closes its socket without waiting for ingestion. Retry
        # only an empty query (command echo immediately followed by prompt).
        if found != prompt or not response.endswith(command + b"\r\n" + prompt):
            return False
        time.sleep(0.1)
    return False
