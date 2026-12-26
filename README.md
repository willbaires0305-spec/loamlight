# Loamlight

An original block-building game for Apple Vision Pro. Dig, gather, craft and build, on your real floor or inside a full-size world.

| Wild Land | Tabletop Isle | Your Room |
|---|---|---|
| ![Wild Land](docs/wild-land.jpg) | ![Tabletop Isle](docs/tabletop-isle.jpg) | ![Your Room](docs/your-room.jpg) |

*Pictures from Apple's Vision Pro simulator.*

## Put it on a Vision Pro

You need a Mac with Xcode 16 or newer, including the visionOS platform (Xcode > Settings > Components).

1. On this page choose **Code > Open with Xcode**, or **Download ZIP** and open `Loamlight.xcodeproj`.
2. On the Vision Pro, open **Settings > General > Remote Devices** and leave it open. Keep the Mac on the same Wi-Fi.
3. In Xcode, open **Window > Devices and Simulators**, pick the Vision Pro and pair it with the code it shows.
4. On the Vision Pro, turn on **Settings > Privacy & Security > Developer Mode**. It restarts.
5. In Xcode, click the blue **Loamlight** project, then the **Loamlight** target, then **Signing & Capabilities**. Pick your Apple Account under **Team**.
6. Change **Bundle Identifier** to something only you would use, such as `com.yourname.loamlight`.
7. Choose the Vision Pro at the top of the window and press **Run** (the play button).

If the headset says the developer is not trusted, approve it in **Settings > General > VPN & Device Management**. With a free Apple Account the app stops opening after 7 days; press Run again to renew it. Saved worlds stay.

## How to play

Look down a little to find the block bar. It follows you.

| Do this | To |
|---|---|
| Look at a block or the floor, quick pinch | Place the selected block |
| Look at a block, pinch and hold | Dig it |
| Pinch a creature | Bop it |
| Drag the green ball | Walk (Wild Land) or move the island (Tabletop Isle) |
| Hammer button | Craft |
| X button | Save and leave |

A game controller also works in Wild Land: left stick walks, right stick turns, A jumps.

**Your Room** uses 25 cm blocks on your real floor and furniture. Allow the room-scanning request so blocks can sit on tables and hide behind furniture. **Wild Land** is a full world with 1 m blocks. **Tabletop Isle** is a tiny island in front of you.

You start with nothing, so dig in Wild Land or on the isle. For a bare room, turn on **Free build** to get every block. Night brings Gloomlings; Glowcap blocks keep them from appearing nearby.

Clear some space before playing. In Wild Land you cannot see your real room, so walk with the green ball, not your feet.

## For developers

`Loamlight/Engine` is the game itself in plain C. `Loamlight/App` is the Vision Pro layer in Swift. Every push runs the engine tests and an Xcode build in GitHub Actions.
