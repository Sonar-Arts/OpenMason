# OpenMason

Open Mason is a game-agnostic engine and toolset, developed in tandem with [Stonebreak](https://github.com/Sonar-Arts/Stonebreak). Our intention is to make it close to what the Aurora engine toolset does for Neverwinter Nights, so that players and developers alike can have access to modding and asset creation tools. Games plug into the editor through plugins (Stonebreak's lives in the Stonebreak repository).


<img width="3002" height="1056" alt="image" src="https://github.com/user-attachments/assets/8363de7f-7e5d-49c7-8ad5-40c407de6736" />



## Running Open Mason

There is no release yet. Every commit that passes CI has the editor packaged for Linux and Windows among the artifacts of its [CI run](https://github.com/Sonar-Arts/OpenMason/actions/workflows/ci.yml) (you need to be signed in to GitHub to download them).

To build it yourself you need a C++23 compiler, CMake 3.25 or newer and Git; on Linux also `xorg-dev libwayland-dev libxkbcommon-dev libfreetype-dev libegl-dev libgl-dev`:

```
cd openmason-engine/cenda
apps/editor/run.sh
```

It builds what changed, then starts the editor. The Java engine modules are for games on Open Mason; the editor does not need them.

A game on the engine, in C++ or C#, needs its [SDK](openmason-engine/docs/sdk.md).

Engine artifacts are published to [GitHub Packages](https://github.com/orgs/Sonar-Arts/packages?repo_name=OpenMason).
