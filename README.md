# DEADLOCK DS — Nintendo DS Homebrew Project

A native Nintendo DS C homebrew demake of **Deadlock**, built with **libnds** (`devkitARM`).

## Features
- **Top Screen (256x192 16-bit DMA-buffered)**: Scrollable occult noir lane, overhead zipline, trooper waves, floating **Soul Orbs** (shoot to Secure/Deny, melee-kill to auto-secure), Rival AI hero, Guardians, and Patrons.
- **Bottom Screen (Interactive Touchscreen)**: Live Hero HUD, tactical ASCII lane radar, and tappable **Curiosity Shop** (Weapon, Vitality, Spirit upgrades).
- **DS Hardware Audio**: Synthesized PSG & noise SFX via `libnds`.

## Controls
| Input | Action |
|---|---|
| **D-Pad** | Move hero |
| **A** | Shoot (auto-aim prioritizes Soul Orbs) |
| **B** | Dash (uses Stamina) |
| **X** | Cast Occult Ability |
| **Y** | Heavy Melee (auto-secures trooper souls) |
| **R** | Ride / Dismount Overhead Zipline |
| **L** | Reload |
| **Stylus** | Tap Curiosity Shop items to buy |
| **START** | Start / Restart match |

## How to Compile into `deadlock_ds.nds`

### Option 1: Zero-Install Cloud Build (GitHub Actions)
1. Create a new GitHub repository and upload all files from this ZIP (including `.github/workflows/build.yml`).
2. Open the **Actions** tab in GitHub and wait ~30 seconds for the build to finish.
3. Download **`deadlock_ds-rom`** from the workflow run artifacts — it contains the compiled **`deadlock_ds.nds`** ROM ready for **melonDS**, **DeSmuME**, **DraStic**, or **TWiLight Menu++**.

### Option 2: Compile Locally with devkitPro
1. Install **devkitPro** (`nds-dev` group):
   - Windows: Use the official [devkitPro Installer](https://github.com/devkitPro/installer/releases) and select **NDS Development**.
   - Linux/macOS/WSL: Install `dkp-pacman` and run `sudo dkp-pacman -S nds-dev`.
2. In this project folder, run:
   ```bash
   make
   ```
3. Launch the generated **`deadlock_ds.nds`** in your DS emulator or copy it to your flashcart / SD card.
