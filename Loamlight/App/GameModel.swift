import GameController
import Observation
import RealityKit
import SwiftUI

@MainActor
@Observable
final class GameModel {
    // Shown in the menu and the hand panel
    var immersion: any ImmersionStyle = .mixed
    var playing = false
    var errorText: String?
    var mode = PlayMode.room
    var selected = Int(LL_LOAM)
    var counts = [Int](repeating: 0, count: Int(LL_BLOCK_COUNT))
    var hearts = 10
    var pick = 0
    var night = false
    var freeBuild = false
    var note = ""

    static let blocks: [Int] = [LL_LOAM, LL_TURF, LL_SLATE, LL_DUNE, LL_COILWOOD, LL_FROND, LL_COILBOARD, LL_GLOWCAP,
                                LL_TIDEGLASS, LL_BRICK, LL_CLOUD, LL_EMBER, LL_LUMEN].map { Int($0) }

    @ObservationIgnored let root = Entity()
    @ObservationIgnored private var world: OpaquePointer?
    @ObservationIgnored private var player = LLPlayer()
    @ObservationIgnored private var blocksView: BlockRenderer?
    @ObservationIgnored private var creatures: CreatureRenderer?
    @ObservationIgnored private var room: RoomScanner?
    @ObservationIgnored private var sky: ModelEntity?
    @ObservationIgnored private var sea: [ModelEntity] = []
    @ObservationIgnored private var orb: ModelEntity?
    @ObservationIgnored private var outline: ModelEntity?
    @ObservationIgnored private var panel: Entity?
    @ObservationIgnored private let sounds = Sounds()

    @ObservationIgnored private var placed = false          // the world has been positioned around the player
    @ObservationIgnored private var lastHead: SIMD3<Float>?
    @ObservationIgnored private var turn: Float = 0         // world heading, radians
    @ObservationIgnored private var eyeY: Float = 0         // smoothed height of the player's feet
    @ObservationIgnored private var orbHome: SIMD3<Float> = [0, 1, -0.6]
    @ObservationIgnored private var orbPull: SIMD3<Float> = .zero
    @ObservationIgnored private var orbHeld = false
    @ObservationIgnored private var islandStart: SIMD3<Float> = .zero
    @ObservationIgnored private var jumpTimer: Float = 0
    @ObservationIgnored private var stickReady = true
    @ObservationIgnored private var panelGoal: SIMD3<Float>?
    @ObservationIgnored private var saveTimer: Float = 0
    @ObservationIgnored private var slowTimer: Float = 0
    @ObservationIgnored private var noteTimer: Float = 0
    @ObservationIgnored private var lastDay: Float = -1

    private struct Press {
        var block: SIMD3<Int32>?
        var spot: SIMD3<Int32>?
        var kind: Int32 = 0
        var roomPoint: SIMD3<Float>?
        var time: Float = 0
        var used = false
    }
    @ObservationIgnored private var press: Press?
    private let holdDelay: Float = 0.28

    // MARK: Starting, saving, leaving

    private func file(_ mode: PlayMode) -> URL { URL.documentsDirectory.appending(path: "\(mode.rawValue).loam") }
    func hasSave(_ mode: PlayMode) -> Bool { FileManager.default.fileExists(atPath: file(mode).path) }

    func prepare(_ mode: PlayMode, fresh: Bool, freeBuild: Bool) {
        leave()
        self.mode = mode
        errorText = nil
        player = LLPlayer()
        if !fresh, let data = try? Data(contentsOf: file(mode)) {
            world = data.withUnsafeBytes { ll_load($0.bindMemory(to: UInt8.self).baseAddress, data.count, &player) }
            if world == nil { errorText = "That save could not be read, so this is a new world." }
        }
        if world == nil {
            world = ll_create(mode.kind, UInt32.random(in: 1...999_999))
            if let world { goToSpawn(world) }
        }
        guard let world else { return }
        ll_set_free_build(world, freeBuild)
        self.freeBuild = freeBuild
        immersion = mode == .land ? .full : .mixed
        playing = true
        syncPanel()
    }
    private func goToSpawn(_ world: OpaquePointer) {
        var x: Float = 0, y: Float = 0, z: Float = 0    // separate variables: Swift forbids overlapping access to `player`
        ll_spawn_point(world, &x, &y, &z)
        player = LLPlayer(x: x, y: y, z: z, vy: 0, grounded: false, in_water: false)
    }
    func save() {
        guard let world else { return }
        var size = 0
        guard let bytes = ll_save(world, &player, &size) else { return }
        defer { ll_free(bytes) }
        do { try Data(bytes: bytes, count: size).write(to: file(mode), options: .atomic) }
        catch { errorText = "The world could not be saved: \(error.localizedDescription)" }
    }
    func leave() {
        room?.stop()
        for child in Array(root.children) { child.removeFromParent() }
        blocksView = nil; creatures = nil; room = nil; sky = nil; sea = []; orb = nil; outline = nil; panel = nil
        if let world { ll_destroy(world) }
        world = nil
        playing = false; placed = false; lastHead = nil; press = nil; panelGoal = nil; turn = 0; orbHeld = false; orbPull = .zero; lastDay = -1
    }

    /// Builds the scene. Called once when the immersive space appears.
    func buildScene(panel: Entity?) async {
        guard world != nil else { return }
        let view = BlockRenderer(lit: mode != .land)
        do { try await view.load() } catch { errorText = "Block textures could not load." }
        blocksView = view
        let mobs = CreatureRenderer()
        creatures = mobs
        view.root.addChild(mobs.root)
        root.addChild(view.root)

        let frame = ModelEntity(mesh: .generateBox(size: 1.04, cornerRadius: 0.04), materials: [UnlitMaterial(color: .white)])
        frame.components.set(OpacityComponent(opacity: 0.3))
        frame.isEnabled = false
        view.root.addChild(frame)
        outline = frame

        let scanner = RoomScanner()
        room = scanner
        root.addChild(scanner.root)
        if mode == .room {      // a plain floor, for before the scan arrives
            let floor = Entity()
            floor.name = "room"
            floor.components.set(CollisionComponent(shapes: [.generateBox(width: 16, height: 0.02, depth: 16).offsetBy(translation: [0, -0.02, 0])], isStatic: true))
            floor.components.set(InputTargetComponent())
            root.addChild(floor)
        }
        scanner.start(scanRoom: mode == .room)

        if mode == .land { await buildSky(under: view.root) }
        if mode != .room {
            let ball = ModelEntity(mesh: .generateSphere(radius: 0.035),
                                   materials: [SimpleMaterial(color: UIColor(red: 0.45, green: 0.85, blue: 0.72, alpha: 1), roughness: 0.25, isMetallic: false)])
            ball.name = "orb"
            ball.components.set(CollisionComponent(shapes: [.generateSphere(radius: 0.06)]))
            ball.components.set(InputTargetComponent())
            ball.components.set(HoverEffectComponent())
            root.addChild(ball)
            orb = ball
        }
        if let panel { self.panel = panel; root.addChild(panel) }
        say(mode == .land ? "Drag the green ball to walk" : mode == .island ? "Drag the green ball to move the isle" : "Look at the floor and pinch to place a block")
    }

    private func buildSky(under parent: Entity) async {
        if let image = BlockArt.sky(), let texture = try? await TextureResource(image: image, options: .init(semantic: .color)) {
            var material = UnlitMaterial()
            material.color = .init(tint: .white, texture: .init(texture))
            let dome = ModelEntity(mesh: .generateSphere(radius: 400), materials: [material])
            dome.scale = [-1, 1, 1]
            root.addChild(dome)
            sky = dome
        }
        // Open water around the edge of the land.
        let blue = UIColor(red: 0.3, green: 0.6, blue: 0.9, alpha: 1)
        for (x, z, w, d) in [(64, -150, 700, 300), (64, 278, 700, 300), (-150, 64, 300, 128), (278, 64, 300, 128)] as [(Float, Float, Float, Float)] {
            let plane = ModelEntity(mesh: .generatePlane(width: w, depth: d), materials: [UnlitMaterial(color: blue)])
            plane.position = [x, 12.8, z]
            parent.addChild(plane)
            sea.append(plane)
        }
    }

    // MARK: Every frame

    func tick(_ delta: Float) {
        guard let world, let view = blocksView else { return }
        let dt = min(delta, 0.05)
        let headMatrix = room?.head
        let head = headMatrix.map { SIMD3($0.columns.3.x, $0.columns.3.y, $0.columns.3.z) } ?? SIMD3<Float>(0, 1.5, 0)
        var forward = headMatrix.map { -SIMD3($0.columns.2.x, 0, $0.columns.2.z) } ?? SIMD3<Float>(0, 0, -1)
        forward = length(forward) > 0.01 ? normalize(forward) : [0, 0, -1]

        // Wait briefly for head tracking, so the world lands around the player and not around the origin.
        if !placed {
            slowTimer += dt
            if headMatrix == nil, slowTimer < 1.5 { return }
            position(view.root, head: head, forward: forward)
            placed = true
            slowTimer = 0
        }
        view.refresh(world, limit: 3)

        switch mode {
        case .land: walk(world, view.root, head: head, forward: forward, dt: dt)
        case .room:
            let p = view.root.convert(position: head, from: nil)
            player.x = p.x; player.z = p.z; player.y = 0
        case .island: moveIsland(view.root)
        }
        lastHead = head
        sky?.position = head

        let damage = ll_tick(world, &player, dt)
        if damage > 0 {
            sounds.play(.hurt)
            if ll_hearts(world) <= 0 {
                ll_heal_full(world)
                if mode == .land { goToSpawn(world); eyeY = player.y }
                else { ll_set_time(world, 0.05) }
                say("You were overwhelmed. Back to safety!")
            }
        }
        let drop = mode == .room ? view.root.position.y / mode.blockSize : 0
        creatures?.update(world, dt: dt, groundDrop: drop)
        updatePress(world, dt: dt)
        updatePanel(head: head, forward: forward, dt: dt)

        noteTimer -= dt
        if noteTimer <= 0, !note.isEmpty { note = "" }
        slowTimer += dt
        if slowTimer > 0.4 {
            slowTimer = 0
            let day = (ll_daylight(world) * 20).rounded() / 20
            if mode == .land, day != lastDay {
                lastDay = day
                ll_set_sun(world, day)
                view.setDaylight(day)
                let d = CGFloat(day)
                let tint = UIColor(red: 0.1 + 0.9 * d, green: 0.12 + 0.88 * d, blue: 0.28 + 0.72 * d, alpha: 1)
                if var material = sky?.model?.materials.first as? UnlitMaterial {
                    material.color.tint = tint
                    sky?.model?.materials = [material]
                }
                let deep = UIColor(red: 0.06 + 0.24 * d, green: 0.14 + 0.46 * d, blue: 0.38 + 0.52 * d, alpha: 1)
                for plane in sea { plane.model?.materials = [UnlitMaterial(color: deep)] }
            }
            let dark = ll_night(world)
            if dark, !night { say(freeBuild ? "Night falls" : "Night falls. Glowcaps keep Gloomlings away.") }
            night = dark
            syncPanel()
        }
        saveTimer += dt
        if saveTimer > 30 { saveTimer = 0; save() }
    }

    private func position(_ entity: Entity, head: SIMD3<Float>, forward: SIMD3<Float>) {
        guard let world else { return }
        var sx: Int32 = 0, sy: Int32 = 0, sz: Int32 = 0
        ll_size(world, &sx, &sy, &sz)
        let size = mode.blockSize
        entity.scale = SIMD3(repeating: size)
        turn = mode == .land ? 0 : atan2(-forward.x, -forward.z)
        entity.orientation = simd_quatf(angle: turn, axis: [0, 1, 0])
        let middle = SIMD3<Float>(Float(sx) / 2, 0, Float(sz) / 2)
        switch mode {
        case .room: entity.position = SIMD3(head.x, 0, head.z) - entity.orientation.act(middle * size)
        case .island:
            let center = head + forward * 1.45
            entity.position = SIMD3(center.x, max(0.3, head.y - 0.8), center.z) - entity.orientation.act(middle * size)
        case .land:
            eyeY = player.y
            turn = openHeading(world, forward: forward)
        }
    }

    /// Tries a pretend walk in eight directions and returns the heading with the longest clear path.
    private func openHeading(_ world: OpaquePointer, forward: SIMD3<Float>) -> Float {
        var best: Float = 0, farthest: Float = -1
        for index in 0..<8 {
            let angle = Float(index) * .pi / 4
            let step = simd_quatf(angle: angle, axis: [0, 1, 0]).inverse.act(forward) * 0.1
            var walker = player
            for _ in 0..<150 {
                ll_player_step(world, &walker, step.x, step.z, false, 0.03)
                if walker.in_water { break }
            }
            let reached = distance(SIMD2(walker.x, walker.z), SIMD2(player.x, player.z))
            if reached > farthest { farthest = reached; best = angle }
        }
        return best
    }

    private func walk(_ world: OpaquePointer, _ entity: Entity, head: SIMD3<Float>, forward: SIMD3<Float>, dt: Float) {
        var move = SIMD3<Float>.zero
        if orbHeld {
            let flat = SIMD3(orbPull.x, 0, orbPull.z)
            let pull = min(length(flat) / 0.12, 1)
            if pull > 0.12 { move = normalize(flat) * pull * 4.5 }
        }
        if let pad = GCController.current?.extendedGamepad {
            let right = SIMD3<Float>(-forward.z, 0, forward.x)
            let stick = forward * pad.leftThumbstick.yAxis.value + right * pad.leftThumbstick.xAxis.value
            if length(stick) > 0.15 { move = stick * 4.5 }
            let look = pad.rightThumbstick.xAxis.value
            if abs(look) > 0.6, stickReady { rotate(look > 0 ? 1 : -1); stickReady = false }
            if abs(look) < 0.3 { stickReady = true }
            if pad.buttonA.isPressed { jump() }
        }
        var step = move * dt
        if let lastHead { step += SIMD3(head.x - lastHead.x, 0, head.z - lastHead.z) }     // real footsteps count too
        let spin = simd_quatf(angle: turn, axis: [0, 1, 0])
        let local = spin.inverse.act(step)
        jumpTimer -= dt
        ll_player_step(world, &player, local.x, local.z, jumpTimer > 0, dt)
        if !player.grounded { jumpTimer = 0 }
        eyeY += (player.y - eyeY) * min(1, dt * 12)
        entity.orientation = spin
        let feet = spin.act(SIMD3(player.x, 0, player.z))
        entity.position = [head.x - feet.x, -eyeY, head.z - feet.z]
    }

    private func moveIsland(_ entity: Entity) {
        guard orbHeld else { return }
        entity.position = islandStart + orbPull
    }

    // MARK: Hand panel

    private func updatePanel(head: SIMD3<Float>, forward: SIMD3<Float>, dt: Float) {
        let ideal = SIMD3(head.x, max(0.5, head.y - (mode == .island ? 0.5 : 0.3)), head.z) + forward * 0.75
        // Stay put until the player has clearly turned or moved away, so buttons are easy to hit.
        if panelGoal == nil || (!orbHeld && distance(panelGoal!, ideal) > 0.38) { panelGoal = ideal }
        guard let goal = panelGoal else { return }
        if let panel {
            let now = distance(panel.position, goal) > 2.5 ? goal : panel.position + (goal - panel.position) * min(1, dt * 6)
            panel.position = now
            let back = head - now
            panel.orientation = simd_quatf(angle: atan2(back.x, back.z), axis: [0, 1, 0]) * simd_quatf(angle: -0.38, axis: [1, 0, 0])
        }
        if !orbHeld { orbHome = panel.map { $0.position + $0.orientation.act([-0.3, 0, 0.02]) } ?? goal }     // just left of the panel
        let pull = length(orbPull) > 0.15 && mode == .land ? normalize(orbPull) * 0.15 : orbPull
        orb?.position = orbHome + (orbHeld ? pull : .zero)
    }
    private func syncPanel() {
        guard let world else { return }
        let fresh = (0..<Int(LL_BLOCK_COUNT)).map { Int(ll_count(world, Int32($0))) }
        if fresh != counts { counts = fresh }
        if hearts != Int(ll_hearts(world)) { hearts = Int(ll_hearts(world)) }
        if pick != Int(ll_pick(world)) { pick = Int(ll_pick(world)) }
    }
    func say(_ text: String) { note = text; noteTimer = 5 }
    func jump() { jumpTimer = 0.15 }

    /// Turns the view (or the isle) by an eighth of a circle.
    func rotate(_ direction: Float) {
        let angle = direction * .pi / 4
        turn += angle
        if mode == .island, let entity = blocksView?.root {
            let middle = SIMD3<Float>(16, 0, 16) * mode.blockSize
            let center = entity.position + entity.orientation.act(middle)
            entity.orientation = simd_quatf(angle: turn, axis: [0, 1, 0])
            entity.position = center - entity.orientation.act(middle)
        }
    }
    func canCraft(_ index: Int) -> Bool {
        _ = counts; _ = pick        // so SwiftUI refreshes when these change
        guard let world else { return false }
        return ll_can_craft(world, Int32(index))
    }
    func craft(_ index: Int) {
        guard let world, ll_craft(world, Int32(index)) else { return }
        sounds.play(.craft)
        syncPanel()
    }

    // MARK: Pinching

    func pressBegan(_ entity: Entity, at point: SIMD3<Float>) {
        guard press == nil, !orbHeld, let world, let view = blocksView else { return }
        if entity.name == "orb" {
            orbHeld = true
            orbPull = .zero
            islandStart = view.root.position
            return
        }
        var found: Entity? = entity
        while let current = found {
            if let creature = current.components[CreatureComponent.self] {
                strike(world, creature.slot)
                press = Press(used: true)
                return
            }
            found = current.parent
        }
        if entity.name == "room" {
            press = Press(roomPoint: point)
            return
        }
        let local = view.root.convert(position: point, from: nil)
        var block: [Int32] = [0, 0, 0], spot: [Int32] = [0, 0, 0]
        guard ll_resolve_hit(world, local.x, local.y, local.z, &block, &spot), inReach(local) else {
            press = Press(used: true)
            return
        }
        press = Press(block: SIMD3(block), spot: SIMD3(spot), kind: ll_get(world, block[0], block[1], block[2]))
    }
    func pressMoved(_ offset: SIMD3<Float>) { if orbHeld { orbPull = offset } }

    func pressEnded() {
        if orbHeld { orbHeld = false; orbPull = .zero; return }
        defer { press = nil; outline?.isEnabled = false }
        guard let press, !press.used, press.time < holdDelay, let world, let view = blocksView else { return }
        if let point = press.roomPoint {
            placeOnRoom(world, view.root, point)
        } else if let spot = press.spot {
            place(world, spot)
        }
    }

    private func inReach(_ local: SIMD3<Float>) -> Bool {
        guard mode == .land else { return true }
        let near = distance(local, SIMD3(player.x, player.y + 1.4, player.z)) < (freeBuild ? 16 : 7)
        if !near { say("Too far away. Walk closer.") }
        return near
    }
    private func strike(_ world: OpaquePointer, _ slot: Int) {
        guard let creature = ll_creature(world, Int32(slot))?.pointee, creature.kind != 0 else { return }
        guard inReach(SIMD3(creature.x, creature.y, creature.z)) else { return }
        let beaten = ll_hit_creature(world, Int32(slot), creature.x - player.x, creature.z - player.z)
        sounds.play(beaten ? .pop : .dig)
        syncPanel()
    }
    private func place(_ world: OpaquePointer, _ spot: SIMD3<Int32>) {
        let placed = withUnsafePointer(to: &player) { body in
            ll_place(world, spot.x, spot.y, spot.z, Int32(selected), mode == .land ? body : nil)
        }
        if placed { sounds.play(.place); syncPanel() }
        else if !freeBuild, ll_count(world, Int32(selected)) < 1 { say("No \(String(cString: ll_block_name(Int32(selected)))) left. Dig some first.") }
    }
    private func placeOnRoom(_ world: OpaquePointer, _ entity: Entity, _ point: SIMD3<Float>) {
        let size = mode.blockSize
        if ll_block_total(world) == 0 {     // the first block sets the grid height, so it sits flush on whatever you chose
            entity.position.y = point.y - (point.y / size + 0.2).rounded(.down) * size
        }
        let head = lastHead ?? point + [0, 1, 0]
        let local = entity.convert(position: point + normalize(head - point) * size * 0.25, from: nil)
        place(world, SIMD3(Int32(local.x.rounded(.down)), Int32(max(0, local.y.rounded(.down))), Int32(local.z.rounded(.down))))
    }

    /// Used by the automatic build check: places blocks and digs one through the same code as real pinches.
    func selfTest() async {
        try? await Task.sleep(for: .seconds(12))      // let the scene finish loading
        guard let world, let view = blocksView else { NSLog("SELFTEST no world FAILED"); return }
        let before = ll_block_total(world)
        if mode == .room {
            guard let floor = root.children.first(where: { $0.name == "room" }) else { return }
            let head = lastHead ?? [0, 1.5, 0]
            func onFloor(_ x: Float, _ z: Float) -> SIMD3<Float> { [head.x + x, 0, head.z + z] }
            for (index, block) in [LL_TURF, LL_BRICK, LL_GLOWCAP, LL_COILBOARD, LL_TIDEGLASS].enumerated() {
                selected = Int(block)
                pressBegan(floor, at: onFloor(-0.9 + Float(index) * 0.45, -3)); pressEnded()
            }
            let placed = ll_block_total(world) - before
            // Stack on top of the first block, then dig that second one by holding.
            guard let press = findBlock(world) else { NSLog("SELFTEST placed=\(placed) FAILED"); return }
            let top = SIMD3<Float>(Float(press.x) + 0.5, Float(press.y) + 1, Float(press.z) + 0.5)
            pressBegan(view.root, at: view.root.convert(position: top, to: nil)); pressEnded()
            let stacked = ll_block_total(world)
            pressBegan(view.root, at: view.root.convert(position: top + [0, 1, 0], to: nil))
            try? await Task.sleep(for: .seconds(2))
            pressEnded()
            NSLog("SELFTEST placed=\(placed) stacked=\(stacked - before) afterDig=\(ll_block_total(world) - before)")
        } else if mode == .land {
            let start = SIMD2(player.x, player.z)
            if let orb { pressBegan(orb, at: orb.position) }
            pressMoved([0, 0, -0.1])
            try? await Task.sleep(for: .seconds(2))
            pressEnded()
            NSLog("SELFTEST walked=\(distance(start, SIMD2(player.x, player.z)))")
        }
    }
    private func findBlock(_ world: OpaquePointer) -> SIMD3<Int32>? {
        for y in Int32(0)..<16 { for z in Int32(0)..<64 { for x in Int32(0)..<64 where ll_get(world, x, y, z) != 0 { return SIMD3(x, y, z) } } }
        return nil
    }

    private func updatePress(_ world: OpaquePointer, dt: Float) {
        guard var current = press else { return }
        defer { if press != nil { press = current } }
        current.time += dt
        guard !current.used, let block = current.block, current.time > holdDelay else { return }
        let time = ll_dig_time(world, current.kind)
        guard time >= 0 else {
            current.used = true
            say(current.kind == Int32(LL_LUMEN) ? "Lumen needs a Slate Pick" : "That will not budge")
            return
        }
        let progress = min(1, (current.time - holdDelay) / time)
        if let outline {
            outline.isEnabled = true
            outline.position = SIMD3<Float>(Float(block.x), Float(block.y), Float(block.z)) + 0.5
            outline.components.set(OpacityComponent(opacity: 0.15 + 0.6 * progress))
        }
        if progress >= 1 {
            current.used = true
            outline?.isEnabled = false
            if ll_get(world, block.x, block.y, block.z) == current.kind, ll_dig(world, block.x, block.y, block.z) {
                sounds.play(.dig)
                syncPanel()
            }
        }
    }
}
