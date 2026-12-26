import RealityKit
import UIKit

/// Keeps one RealityKit entity per 16-block-wide column of the world, and rebuilds the ones that change.
@MainActor
final class BlockRenderer {
    let root = Entity()
    private var solids: [Int: ModelEntity] = [:]
    private var waters: [Int: ModelEntity] = [:]
    private var versions: [Int: Int] = [:]
    private var texture: TextureResource?
    private let lit: Bool
    private var tint = UIColor.white

    /// `lit` uses the real room's light on the blocks; otherwise the world has its own day and night.
    init(lit: Bool) { self.lit = lit }

    func load() async throws {
        guard let sheet = BlockArt.sheet else { return }
        texture = try await TextureResource(image: sheet, options: .init(semantic: .color))
    }

    private func unlit(_ color: UIColor, opacity: Float? = nil) -> any Material {
        var material = UnlitMaterial()
        material.color = .init(tint: color, texture: texture.map { .init($0) })
        if let opacity { material.blending = .transparent(opacity: .init(floatLiteral: opacity)) }
        return material
    }
    private func solidMaterials() -> [any Material] {
        var sun: any Material = unlit(tint)
        if lit, let texture {
            var physical = PhysicallyBasedMaterial()
            physical.baseColor = .init(tint: .white, texture: .init(texture))
            physical.roughness = 0.85
            physical.metallic = 0.0
            sun = physical
        }
        return [sun, unlit(.white), unlit(tint, opacity: 0.55)]
    }

    func setDaylight(_ day: Float) {
        guard !lit else { return }
        let d = CGFloat(day)
        tint = UIColor(red: 0.2 + 0.8 * d, green: 0.24 + 0.76 * d, blue: 0.42 + 0.58 * d, alpha: 1)
        let solid = solidMaterials(), water = unlit(tint, opacity: 0.75)
        for entity in solids.values { entity.model?.materials = solid }
        for entity in waters.values { entity.model?.materials = [water] }
    }

    /// Rebuilds up to `limit` changed columns. Returns how many were rebuilt.
    @discardableResult
    func refresh(_ world: OpaquePointer, limit: Int) -> Int {
        var done = 0
        while done < limit {
            let chunk = ll_next_dirty(world)
            if chunk < 0 { break }
            rebuild(world, Int(chunk))
            done += 1
        }
        return done
    }

    private func descriptor(_ part: LLPart, material: UInt32) -> MeshDescriptor? {
        let count = Int(part.vertex_count)
        guard count > 0, let p = part.positions, let n = part.normals, let t = part.uvs, let i = part.indices else { return nil }
        var mesh = MeshDescriptor()
        mesh.positions = MeshBuffers.Positions((0..<count).map { SIMD3(p[$0 * 3], p[$0 * 3 + 1], p[$0 * 3 + 2]) })
        mesh.normals = MeshBuffers.Normals((0..<count).map { SIMD3(n[$0 * 3], n[$0 * 3 + 1], n[$0 * 3 + 2]) })
        mesh.textureCoordinates = MeshBuffers.TextureCoordinates((0..<count).map { SIMD2(t[$0 * 2], t[$0 * 2 + 1]) })
        mesh.primitives = .triangles(Array(UnsafeBufferPointer(start: i, count: Int(part.index_count))))
        mesh.materials = .allFaces(material)
        return mesh
    }

    private func rebuild(_ world: OpaquePointer, _ chunk: Int) {
        var mesh = LLMesh()
        ll_mesh(world, Int32(chunk), &mesh)
        defer { ll_mesh_free(&mesh) }
        let version = (versions[chunk] ?? 0) + 1
        versions[chunk] = version

        let parts = [descriptor(mesh.parts.0, material: 0), descriptor(mesh.parts.1, material: 1), descriptor(mesh.parts.2, material: 2)]
        let solid = entity(chunk, in: &solids)
        if let resource = resource(parts.compactMap { $0 }) {
            solid.model = ModelComponent(mesh: resource, materials: solidMaterials())
            if lit { solid.components.set(GroundingShadowComponent(castsShadow: true)) }
            Task {
                guard let shape = try? await ShapeResource.generateStaticMesh(from: resource), versions[chunk] == version else { return }
                solid.components.set(CollisionComponent(shapes: [shape], isStatic: true))
                solid.components.set(InputTargetComponent())
            }
        } else {
            solid.model = nil
            solid.components.remove(CollisionComponent.self)
        }

        let water = entity(chunk, in: &waters)
        if let resource = resource([descriptor(mesh.parts.3, material: 0)].compactMap { $0 }) {
            water.model = ModelComponent(mesh: resource, materials: [unlit(tint, opacity: 0.75)])
        } else {
            water.model = nil
        }
    }
    private func resource(_ parts: [MeshDescriptor]) -> MeshResource? { parts.isEmpty ? nil : try? MeshResource.generate(from: parts) }
    private func entity(_ chunk: Int, in store: inout [Int: ModelEntity]) -> ModelEntity {
        if let found = store[chunk] { return found }
        let made = ModelEntity()
        store[chunk] = made
        root.addChild(made)
        return made
    }
}
