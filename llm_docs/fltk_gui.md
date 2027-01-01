# The legacy FLTK GUI (`src/gui`, `burrtools-legacy`)

**Frozen.** `burrtools` is the Qt GUI (`src/qtgui`); UI changes go there and
only there. What may still change here:

- what a change in `src/lib`, `src/tools` or the shared parts of `src/uicore`
  makes necessary, so that it builds and shows what it showed;
- a crash, or the loss of a user's data. Fix it in the library or in uicore
  when the cause is there, so that the Qt GUI gets the fix too.

Not here: features, layout, wording, look, new settings, anything ported from
the Qt GUI. It is still released, so CI builds it and runs its self-check
(`just check-gui`).

## Widget ownership

- FLTK widgets constructed between an `Fl_Group`'s `begin()` and `end()` are automatically adopted by the enclosing group.
- Do not manually `delete` FLTK child widgets owned by groups; the parent destructor handles them.
