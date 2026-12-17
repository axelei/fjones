#include "dos_banner.h"

/* Made by tools/gen_dos_banner.py (figlet's Colossal font): do not edit. */

static const char *const banner0[] = {
    "88888888888888888b.        d8888888b    888888    d8P 88888888888888888",
    "888       888   Y88b      d888888888b   888888   d8P    888  888",
    "888       888    888     d88P88888888b  888888  d8P     888  888",
    "8888888   888   d88P    d88P 888888Y88b 888888d88K      888  8888888",
    "888       8888888P\"    d88P  888888 Y88b8888888888b     888  888",
    "888       888 T88b    d88P   888888  Y88888888  Y88b    888  888",
    "888       888  T88b  d8888888888888   Y8888888   Y88b   888  888",
    "888       888   T88bd88P     888888    Y888888    Y88b88888888888888888",
};

static const char *const banner1[] = {
    "  888888 .d88888b. 888b    8888888888888 .d8888b.     .d8888b. 8888888b.",
    "    \"88bd88P\" \"Y88b8888b   888888       d88P  Y88b   d88P  Y88b888  \"Y88b",
    "     888888     88888888b  888888       Y88b.             .d88P888    888",
    "     888888     888888Y88b 8888888888    \"Y888b.         8888\" 888    888",
    "     888888     888888 Y88b888888           \"Y88b.        \"Y8b.888    888",
    "     888888     888888  Y88888888             \"888   888    888888    888",
    "     88PY88b. .d88P888   Y8888888       Y88b  d88P   Y88b  d88P888  .d88P",
    "     888 \"Y88888P\" 888    Y8888888888888 \"Y8888P\"     \"Y8888P\" 8888888P\"",
    "   .d88P",
    " .d88P\"",
    "888P\"",
};

const char *const *dos_banner(int which, int *rows)
{
    static const char *const *const all[] = { banner0, banner1 };
    static const int count[] = { sizeof banner0 / sizeof banner0[0],
                                 sizeof banner1 / sizeof banner1[0] };
    *rows = count[which];
    return all[which];
}
