import ARKit
import QuartzCore
import RealityKit

/// Head position for every mode, and in a room also the shape of the real furniture and floor.
@MainActor
final class RoomScanner {
    let root = Entity()
    private let session = ARKitSession()
    private let tracking = WorldTrackingProvider()
    private var pieces: [UUID: ModelEntity] = [:]
    private var task: Task<Void, Never>?

    func start(scanRoom: Bool) {
        task = Task {
            var providers: [any DataProvider] = []
            if WorldTrackingProvider.isSupported { providers.append(tracking) }
            var scan: SceneReconstructionProvider?
            if scanRoom, SceneReconstructionProvider.isSupported {
                let answer = await session.requestAuthorization(for: [.worldSensing])
                if answer[.worldSensing] == .allowed {
                    let provider = SceneReconstructionProvider()
                    scan = provider
                    providers.append(provider)
                }
            }
            guard !providers.isEmpty, !Task.isCancelled else { return }
            do { try await session.run(providers) } catch { return }
            guard let scan else { return }
            for await update in scan.anchorUpdates {
                if Task.isCancelled { return }
                await apply(update)
            }
        }
    }
    func stop() {
        task?.cancel()
        session.stop()
    }

    var head: simd_float4x4? {
        guard tracking.state == .running else { return nil }
        return tracking.queryDeviceAnchor(atTimestamp: CACurrentMediaTime())?.originFromAnchorTransform
    }

    private func apply(_ update: AnchorUpdate<MeshAnchor>) async {
        let anchor = update.anchor
        if update.event == .removed {
            pieces.removeValue(forKey: anchor.id)?.removeFromParent()
            return
        }
        guard let shape = try? await ShapeResource.generateStaticMesh(from: anchor) else { return }
        let piece = pieces[anchor.id] ?? ModelEntity()
        piece.name = "room"
        piece.transform = Transform(matrix: anchor.originFromAnchorTransform)
        piece.components.set(CollisionComponent(shapes: [shape], isStatic: true))
        piece.components.set(InputTargetComponent())
        // Real furniture hides the blocks behind it.
        if let mesh = Self.mesh(anchor.geometry) { piece.model = ModelComponent(mesh: mesh, materials: [OcclusionMaterial()]) }
        if pieces[anchor.id] == nil {
            pieces[anchor.id] = piece
            root.addChild(piece)
        }
    }
    private static func mesh(_ geometry: MeshAnchor.Geometry) -> MeshResource? {
        let source = geometry.vertices, faces = geometry.faces
        guard source.count > 0, faces.count > 0, faces.bytesPerIndex == 4 else { return nil }
        let base = source.buffer.contents().advanced(by: source.offset)
        let positions: [SIMD3<Float>] = (0..<source.count).map {
            let p = base.advanced(by: $0 * source.stride).assumingMemoryBound(to: Float.self)
            return [p[0], p[1], p[2]]
        }
        let count = faces.count * 3
        let indices = Array(UnsafeBufferPointer(start: faces.buffer.contents().bindMemory(to: UInt32.self, capacity: count), count: count))
        var descriptor = MeshDescriptor()
        descriptor.positions = MeshBuffers.Positions(positions)
        descriptor.primitives = .triangles(indices)
        return try? MeshResource.generate(from: [descriptor])
    }
}
