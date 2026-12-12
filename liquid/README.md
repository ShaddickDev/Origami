# Origami Liquid

Real liquid glass for Hyprland: what's behind a frame, a bar or Spotlight
bends at the glass's edges, splits into colour, and catches the light. It is
the Hyprland plugin behind **Liquid** on Origami's Glass page, built from
Origami and loaded by the `origami.glass` module; it is never installed on
its own.

## Where it comes from

Origami Liquid is based on [HyprGlass](https://github.com/hyprnux/hyprglass)
v1.2.0 (the release for Hyprland 0.57.2), by Jeremy Trufier and its
contributors, under the BSD 3-Clause License kept in [LICENSE](LICENSE).
Its names were changed so it can't be mistaken for HyprGlass or load beside
it under the same name:

| HyprGlass | Origami Liquid |
|---|---|
| `hyprglass.so` | `origami-liquid.so` |
| `hl.plugin.hyprglass`, `plugin:hyprglass:…` | `hl.plugin.origami_liquid`, `plugin:origami_liquid:…` |
| `hyprglass_item_v1` protocol | `origami_liquid_item_v1` |
| `hyprctl hyprglass …`, `hyprglass>>…` events | `hyprctl origami_liquid …`, `origami_liquid>>…` |

Everything HyprGlass's README says about its options holds here under the
new names.

## Building

```sh
make            # origami-liquid.so, against the installed Hyprland's headers
make test       # its own tests, which need no Hyprland
```

A plugin must be built against the exact Hyprland it loads into: after a
Hyprland update it's rebuilt. Built for another Hyprland, it stays paused
rather than crashing it.
