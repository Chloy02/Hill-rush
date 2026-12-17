<!--
SPDX-FileCopyrightText: 2026 Hill Rush contributors
SPDX-License-Identifier: CC-BY-SA-4.0
-->
# Security policy

## Reporting a vulnerability

Please report security problems **privately**: use **Report a vulnerability** on the repository's **Security** tab on GitHub. Do not open a public issue, pull request or discussion about them.

Include what you can:

- the version (`hillrush --version`) and your platform;
- what an attacker can do, and the steps or input that trigger it;
- whether it needs a network peer, such as another player in an online race.

The maintainers will acknowledge your report, work on a fix with you, and agree with you when the problem is made public. You will be credited in the release notes unless you prefer not to be.

## Scope

Everything in this repository is in scope, especially what is reachable over the network: online races (UDP port 47821), room discovery on the local network (UDP port 47820) and the code that decodes their messages. Problems in the vendored libraries in `third_party/` are welcome too; the maintainers will pass them on upstream.

## Online races: known limits

Online races are made for friends on the same network (or a virtual one such as Tailscale), not for public matchmaking. These limits are by design, so reports about them are not needed:

- **Nothing is encrypted or authenticated.** ENet carries every message in the clear, so anyone on the path can read or change the traffic, and anyone who can reach a room can try to join it.
- **The host runs the room.** The host's game decides the race and the results, so a host can cheat.
- **Discovery answers anyone on the local network.** A hosting game answers discovery broadcasts on UDP port 47820 with its room's name, player count and version.

Bugs that crash or hang the game with network input, or that let a peer do more than these limits allow, are in scope and very welcome.

## Supported versions

Security fixes go into the latest release.
