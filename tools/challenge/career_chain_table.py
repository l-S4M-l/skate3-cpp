# SPDX-License-Identifier: GPL-3.0-only
"""Rewrites the generated challenge list of research/CAREER_CHAIN.md from a sweep of the game-side challenge flow.

    skate3_challenge_bridge_check "<game data folder>" --all --tsv > sweep.tsv
    python -B tools/challenge/career_chain_table.py sweep.tsv [research/CAREER_CHAIN.md [story_ids.txt]]

story_ids.txt (optional): the challenges the career reaches, one id per line: the `CAREER completed <id>` lines of a game run
with `--career-complete all` on a new profile (every challenge the progression makes available, completed pass after pass).
With it each row says whether the challenge is part of the story, and the summary counts the story's challenges.

The sweep (tools/deck_viewer/challenge_bridge_check.cpp) runs every challenge of the run-time catalogue through the deck
viewer's MissionHost + ChallengeBridge without the renderer: sign up (or a direct start), the retail state graph, the owned
objectives completed by force, the end dialog answered with Continue. Its rows are tab separated: id, family, district,
vault (the `challenges` record's vault: the base bank or a DLC pack's), graph, outcome, end state, frames, script errors.
Nothing from the game's data is written: ids, families and vault names only.
"""
import sys
from collections import OrderedDict

BEGIN = "<!-- BEGIN GENERATED CHALLENGE LIST (tools/challenge/career_chain_table.py) -->"
END = "<!-- END GENERATED CHALLENGE LIST -->"

PACKS = OrderedDict([
    ("challengebanks/main", "Base game"),
    ("dlc_mmcn", "Maloof Money Cup 2010 NYC"),
    ("dlc_dwgh", "Danny Way's Hawaiian Dream"),
    ("dlc_player1", "After Dark"),
    ("dlc_play", "San Van Party Pack"),
    ("dlc_creator", "Skate.Create Upgrade Pack"),
])


def pack_of(vault):
    for key, name in PACKS.items():
        if vault.endswith(key):
            return name
    return vault or "(no challenges record)"


def status_of(outcome, state, errors):
    direct = outcome.endswith("(no sign-up poster)")
    base = outcome.replace(" (no sign-up poster)", "")
    if base in ("owned", "killed"):
        text = "retail graph runs start to finish (objectives forced)"
    elif base == "running":
        text = "retail graph stops in `%s`: the game does not send what it waits for yet" % state
    elif base == "finished (Party Play)":
        text = "retail graph runs start to finish (a Party Play game of two auto-players)"
    elif base == "abandoned":
        text = "retail graph ends Abandoned"
    elif base == "no graph":
        text = "no state graph started"
    else:
        text = base
    if direct:
        text += "; no walk-up sign-up in the host (started directly)"
    if errors not in ("", "0"):
        text += "; %s script error(s)" % errors
    return text


def scope_of(ident, family, story):
    """Whether the career reaches the challenge, else what kind of record it is."""
    base = family
    if base.startswith("dlc_") and "_" in base[4:]:
        base = base[4:].split("_", 1)[1]
    if ident in story:
        return "story"
    if base == "own_the_lots":
        return "story (through its activities)" if any(other.startswith(ident + "_") for other in story) else "not in the story"
    if base in ("own_the_spots_battles", "hall_of_meats_battles", "s_k_a_t_e"):
        return "Party Play / online event"
    if base == "dominations":
        return "online event (never offered by the career; alone it ends without a result: CAREER_STORY.md 15b)"
    if base == "freeskate_locations":
        return "free-skate location (walk-in, has no result)"
    if base in ("teleports", "gotos"):
        return "teleporter (walk-through, has no result)"
    if base == "freeskate_activities_survival":
        return "not offered by any lot"
    if base == "1ups":
        return "Party Play / online event"
    return "never activated by the progression"


def main():
    sweep = sys.argv[1]
    doc = sys.argv[2] if len(sys.argv) > 2 else "research/CAREER_CHAIN.md"
    story = set()
    if len(sys.argv) > 3:
        with open(sys.argv[3], encoding="utf-8-sig") as handle:
            story = {line.strip() for line in handle if line.strip()}
    rows = []
    summary = ""
    with open(sweep, encoding="utf-8-sig") as handle:
        for line in handle:
            line = line.rstrip("\r\n")
            if line.startswith("CHALLENGE_BRIDGE sweep:"):
                summary = line
                continue
            cells = line.split("\t")
            if len(cells) >= 9:
                rows.append(cells[:9])
    groups = OrderedDict()
    for name in PACKS.values():
        groups[name] = OrderedDict()
    for cells in rows:
        ident, family, district, vault, graph, outcome, state, _frames, errors = cells
        groups.setdefault(pack_of(vault), OrderedDict()).setdefault(family, []).append(
            (ident, district, graph, status_of(outcome, state, errors), scope_of(ident, family, story) if story else "", outcome))
    out = [BEGIN, "", "## Every challenge (generated)", ""]
    out.append("Source of every row: the `challenges` record of that name in the vault of its group (db.big `data/db/challengebanks/main`, or the")
    out.append("pack's own bank), its `StateGraph` (column Graph: `data/db/challenge_stategraph/<graph>`), read at run time. Status = the outcome of")
    out.append("`skate3_challenge_bridge_check <data> --all` (the game-side flow without the renderer; objectives completed by force), i.e. how far")
    out.append("the retail graph gets with what the game answers today. Test = that sweep for every row; `<id> --expect owned` for one.")
    out.append("")
    if summary:
        out.append("Last sweep: `%s`" % summary)
        out.append("")
    if story:
        in_story = [item for families in groups.values() for items in families.values() for item in items if item[4].startswith("story")]
        done = [item for item in in_story if item[5].split(" ")[0] in ("owned", "killed")]
        out.append("The story (column Story; `--career-complete all` on a new profile): %d of the %d catalogue challenges; %d of them run start to"
                   % (len(in_story), len(rows), len(done)))
        out.append("finish in the sweep. The others are not part of the career: Party Play / online events, free-skate locations and teleporters")
        out.append("(no result by design), and records no progression action ever activates.")
        rest = [item[0] for item in in_story if item not in done]
        if rest:
            out.append("Story challenges the sweep's scripted player does not finish: %s." % ", ".join("`%s`" % ident for ident in rest))
        out.append("")
    for pack, families in groups.items():
        count = sum(len(v) for v in families.values())
        if not count:
            continue
        out.append("### %s (%d)" % (pack, count))
        out.append("")
        out.append("| Challenge | Family | District | Graph | Status |" + (" Story |" if story else ""))
        out.append("|---|---|---|---|---|" + ("---|" if story else ""))
        for family, items in families.items():
            for ident, district, graph, status, scope, _outcome in items:
                out.append("| `%s` | %s | %s | %s | %s |" % (ident, family, district, graph or "-", status) + (" %s |" % scope if story else ""))
        out.append("")
    out.append(END)
    block = "\n".join(out) + "\n"
    with open(doc, encoding="utf-8", newline="") as handle:
        text = handle.read()
    newline = "\r\n" if "\r\n" in text else "\n"
    block = block.replace("\n", newline)
    if BEGIN in text and END in text:
        head = text[: text.index(BEGIN)]
        tail = text[text.index(END) + len(END):].lstrip("\r\n")
        text = head + block + tail
    else:
        text = text.rstrip("\r\n") + newline + newline + block
    with open(doc, "w", encoding="utf-8", newline="") as handle:
        handle.write(text)
    print("career_chain_table: %d challenges in %d groups -> %s" % (len(rows), sum(1 for g in groups.values() if g), doc))


if __name__ == "__main__":
    main()
