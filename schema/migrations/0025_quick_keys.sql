-- SPDX-License-Identifier: Apache-2.0
-- Contract v0, migration 25: the "quick_save" and "quick_load" actions (F5 and F9).
-- Pressed in the world (no screen over it), the first writes the quicksave slot (when the game's
-- Save settings have one) and the second loads it. Players can rebind them. The engine gives
-- older packages the same default bindings.

INSERT OR IGNORE INTO input_action (id, kind, name, rebindable, context) VALUES
    ('quick_save', 'button', 'Quick save', 1, 'always'),
    ('quick_load', 'button', 'Quick load', 1, 'always');

INSERT OR IGNORE INTO input_binding (action, device, control, scale) VALUES
    ('quick_save', 'keyboard', 'F5', 1.0), ('quick_load', 'keyboard', 'F9', 1.0);
