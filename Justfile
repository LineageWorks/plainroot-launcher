set shell := ["bash", "-cu"]
set positional-arguments

locale := "system"

build:
    ./scripts/build-workspace.sh

run *args:
    @../scripts/run-workspace.sh --locale {{quote(locale)}} plainroot-launcher/po plainroot-launcher/plainroot-launcher "$@"

test *args:
    ./scripts/build-workspace.sh --test "$@"
