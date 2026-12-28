# Bandit apps

The app catalog of Bandit, the edition of Open UV-5R Mini for the Baofeng UV-5R Mini. Bandit Control reads it from this branch
and offers these apps under **Bandit Apps**. Every app here is built for Bandit's app interface (1.212), so it installs on
Bandit 1.18 and later. The official firmware's apps are in the project's own catalog (Sean's Apps in Bandit Control).

| App | Version | By | What it does |
| --- | --- | --- | --- |
| SDR | 1.12 | @cvhviz | A panadapter: the band around a frequency, signals listed, WFM broadcast, tuning to what it finds. Receive only |
| TEXT | 2.0 | Open UV-5R Mini (MegaTheLEGEND and contributors) | Text messages to other radios with this app. Experimental |

TEXT is from [MegaTheLEGEND/UV-5R-Mini-Apps](https://github.com/MegaTheLEGEND/UV-5R-Mini-Apps), unchanged, rebuilt for Bandit.
Licence: LICENSE.md (MIT with the Commons Clause and a credit condition): you may use and share these apps with credit, not sell them.

Layout, as the Open UV-5R Mini site has it: `market/index.json` (the system these are built for, and each app's file, size and
CRC), `market/<version>/x-<app>.bin`, `apps/index.json` (sources and manifests), `apps/pictures/<app>.png`.
