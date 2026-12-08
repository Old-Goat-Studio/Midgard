# SPDX-License-Identifier: Apache-2.0
"""midgard.text and the language functions (milestone 6.4 step 2)."""
from test_scripting import needs_scripting, simulate, write_script

from midgard_editor.cook import cook
from midgard_editor.scene_model import Entity


@needs_scripting
def test_scripts_say_text_in_the_players_language(project, tmp_path):
    write_script(project, "speaker", '''
import midgard

def on_start(entity):
    print("LANG", midgard.language(), [l["code"] for l in midgard.languages()])
    print("SAY", midgard.text("{count, plural, one {# wolf} other {# wolves}}", count=1),
          midgard.text("{count, plural, one {# wolf} other {# wolves}}", count=3.0),
          midgard.text("{who, select, she {her} other {them}}", who="she"),
          midgard.text("engine.saves.saved"), midgard.text("{x} stays", y=1))
    midgard.set_language("fr")
    print("FR", midgard.language(),
          midgard.text("{count, plural, one {# wolf} other {# wolves}}", count=0),
          midgard.text("engine.saves.saved"))
    try:
        midgard.set_language("zz")
    except ValueError as e:
        print("NOLANG", e)
    midgard.set_language("en")
    print("EN", midgard.language(), midgard.text("engine.saves.saved"))
''')
    project.put_entity(Entity(project.next_entity_id(), "Speaker", None, {
        "transform": {}, "script": {"module": "speaker"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    pack = package / "languages" / "fr"
    pack.mkdir(parents=True)
    (pack / "pack.json").write_text('{"code": "fr", "name": "Fran\u00e7ais"}', "utf-8")
    (pack / "strings.po").write_text(
        'msgctxt "engine.saves.saved"\nmsgid "Saved."\nmsgstr "Sauvegardé."\n', "utf-8")
    _scene, run = simulate(package, 6, "--world", str(tmp_path / "world"),
                           "--player-profile", str(tmp_path / "profile"))
    assert run.returncode == 0, run.stderr
    lines = {x.split(" ")[0]: x for x in run.stdout.splitlines()
             if x.split(" ")[0] in ("LANG", "SAY", "FR", "NOLANG", "EN")}
    assert lines["LANG"] == "LANG en ['en', 'fr']"
    assert lines["SAY"] == "SAY 1 wolf 3 wolves her Saved. {x} stays"
    # (French says zero in the singular)
    assert lines["FR"].startswith("FR fr 0 wolf Sauvegard")  # (the é: the console's codepage)
    assert lines["NOLANG"].startswith("NOLANG ")
    assert lines["EN"] == "EN en Saved."


@needs_scripting
def test_the_runtime_can_run_in_the_pseudo_language(project, tmp_path):
    write_script(project, "pseudo", '''
import midgard

def on_start(entity):
    print("PSEUDO", midgard.language(), midgard.text("engine.saves.saved"),
          midgard.text("{n, plural, one {# wolf} other {# wolves}}", n=2))
''')
    project.put_entity(Entity(project.next_entity_id(), "Speaker", None, {
        "transform": {}, "script": {"module": "pseudo"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    _scene, run = simulate(package, 4, "--world", str(tmp_path / "world"),
                           "--language", "pseudo")
    assert run.returncode == 0, run.stderr
    line = next(x for x in run.stdout.splitlines() if x.startswith("PSEUDO"))
    assert line.startswith("PSEUDO pseudo ")
    assert line.count("[") == 2 and line.count("~") >= 2  # (both: the engine's, and in place)
