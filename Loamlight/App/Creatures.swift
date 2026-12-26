import RealityKit
import UIKit

struct CreatureComponent: Component { var slot: Int }

/// Original creatures: the round, leaf-sailed Tuftling and the lantern-eyed Gloomling.
@MainActor
final class CreatureRenderer {
    let root = Entity()
    private var shown: [Int32: Entity] = [:]
    private var clock: Float = 0

    init() { CreatureComponent.registerComponent() }

    /// `groundDrop` lowers creatures standing on the bottom layer, so in a room they touch the real floor.
    func update(_ world: OpaquePointer, dt: Float, groundDrop: Float) {
        clock += dt
        var alive = Set<Int32>()
        for slot in 0..<Int(LL_MAX_CREATURES) {
            guard let creature = ll_creature(world, Int32(slot))?.pointee, creature.kind != 0 else { continue }
            alive.insert(creature.uid)
            let entity = shown[creature.uid] ?? {
                let made = creature.kind == Int32(LL_TUFTLING) ? Self.tuftling() : Self.gloomling()
                made.components.set(InputTargetComponent())
                made.components.set(CollisionComponent(shapes: [.generateSphere(radius: 0.5).offsetBy(translation: [0, 0.45, 0])]))
                root.addChild(made)
                shown[creature.uid] = made
                return made
            }()
            entity.components.set(CreatureComponent(slot: slot))
            let gloom = creature.kind == Int32(LL_GLOOMLING)
            let phase = clock * (gloom ? 2.2 : 7) + Float(creature.uid)
            let bob = gloom ? 0.25 + sin(phase) * 0.08 : abs(sin(phase)) * 0.07
            let y = creature.y < 0.01 ? -groundDrop : creature.y
            entity.position = [creature.x, y + bob, creature.z]
            entity.orientation = simd_quatf(angle: creature.yaw, axis: [0, 1, 0]) * simd_quatf(angle: sin(phase) * 0.06, axis: [0, 0, 1])
            entity.scale = SIMD3(repeating: creature.hurt > 0 ? 1.18 : 1)
        }
        for (uid, entity) in shown where !alive.contains(uid) {
            entity.removeFromParent()
            shown[uid] = nil
        }
    }

    private static func ball(_ radius: Float, _ color: UIColor, at position: SIMD3<Float>, scale: SIMD3<Float> = .one, glow: Bool = false) -> ModelEntity {
        let material: any Material = glow ? UnlitMaterial(color: color) : SimpleMaterial(color: color, roughness: 0.8, isMetallic: false)
        let entity = ModelEntity(mesh: .generateSphere(radius: radius), materials: [material])
        entity.position = position
        entity.scale = scale
        return entity
    }
    private static func tuftling() -> Entity {
        let body = Entity()
        let cream = UIColor(red: 1, green: 0.86, blue: 0.7, alpha: 1), ink = UIColor(red: 0.2, green: 0.13, blue: 0.25, alpha: 1)
        let leaf = UIColor(red: 0.35, green: 0.8, blue: 0.62, alpha: 1), coral = UIColor(red: 0.95, green: 0.5, blue: 0.42, alpha: 1)
        body.addChild(ball(0.34, cream, at: [0, 0.42, 0], scale: [1, 0.92, 1.08]))
        body.addChild(ball(0.16, UIColor.white, at: [0, 0.34, 0.24], scale: [1.2, 0.9, 0.8]))
        for side: Float in [-1, 1] {
            body.addChild(ball(0.05, ink, at: [side * 0.15, 0.5, 0.31]))
            body.addChild(ball(0.09, coral, at: [side * 0.15, 0.08, 0.05], scale: [1, 0.8, 1.4]))
            body.addChild(ball(0.05, coral, at: [side * 0.24, 0.4, 0.25], scale: [1, 0.6, 0.5]))
        }
        body.addChild(ball(0.2, leaf, at: [0, 0.86, -0.08], scale: [0.16, 1.15, 0.85]))   // the sail
        body.addChild(ball(0.12, leaf, at: [0, 0.6, -0.36], scale: [0.2, 1, 1.2]))
        return body
    }
    private static func gloomling() -> Entity {
        let body = Entity()
        let dusk = UIColor(red: 0.16, green: 0.12, blue: 0.3, alpha: 1), veil = UIColor(red: 0.36, green: 0.24, blue: 0.56, alpha: 1)
        let ember = UIColor(red: 1, green: 0.62, blue: 0.24, alpha: 1)
        body.addChild(ball(0.3, dusk, at: [0, 0.62, 0], scale: [1.1, 0.85, 1.1]))
        body.addChild(ball(0.3, veil, at: [0, 0.74, 0], scale: [1.3, 0.35, 1.3]))
        for (x, y) in [(-0.14, 0.6), (0.14, 0.6), (0, 0.75)] as [(Float, Float)] {
            body.addChild(ball(0.055, ember, at: [x, y, 0.33], glow: true))
        }
        for i in 0..<5 {      // trailing ribbons
            let a = Float(i) / 5 * 2 * .pi
            body.addChild(ball(0.07, veil, at: [cos(a) * 0.18, 0.26, sin(a) * 0.18], scale: [0.6, 3, 0.6]))
        }
        return body
    }
}
