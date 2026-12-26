import RealityKit
import SwiftUI

struct PlayView: View {
    @Environment(GameModel.self) private var game
    @Environment(\.openWindow) private var openWindow
    @Environment(\.scenePhase) private var phase
    @State private var updates: EventSubscription?
    @State private var pressing = false

    var body: some View {
        RealityView { content, attachments in
            content.add(game.root)
            await game.buildScene(panel: attachments.entity(for: "panel"))
            updates = content.subscribe(to: SceneEvents.Update.self) { event in
                let delta = Float(event.deltaTime)
                MainActor.assumeIsolated { game.tick(delta) }
            }
        } attachments: {
            Attachment(id: "panel") { HandPanel().environment(game) }
        }
        .gesture(
            DragGesture(minimumDistance: 0)
                .targetedToAnyEntity()
                .onChanged { value in
                    let start = value.convert(value.startLocation3D, from: .local, to: .scene)
                    if !pressing {
                        pressing = true
                        game.pressBegan(value.entity, at: start)
                    }
                    game.pressMoved(value.convert(value.location3D, from: .local, to: .scene) - start)
                }
                .onEnded { _ in
                    pressing = false
                    game.pressEnded()
                }
        )
        .handlesGameControllerEvents(matching: .gamepad)
        .onDisappear {
            updates?.cancel()
            game.save()
            game.leave()
            openWindow(id: "menu")
        }
        .onChange(of: phase) { _, now in if now != .active { game.save() } }
        .task { if UserDefaults.standard.string(forKey: "demo") != nil { await game.selfTest() } }
    }
}

struct HandPanel: View {
    @Environment(GameModel.self) private var game
    @Environment(\.dismissImmersiveSpace) private var dismissSpace
    @State private var crafting = false

    var body: some View {
        VStack(spacing: 10) {
            HStack(spacing: 12) {
                if !game.freeBuild, game.mode != .island {
                    Label("\(game.hearts)", systemImage: "heart.fill").foregroundStyle(.pink)
                }
                Image(systemName: game.night ? "moon.stars.fill" : "sun.max.fill").foregroundStyle(.yellow)
                Text(game.note.isEmpty ? String(cString: ll_block_name(Int32(game.selected))) : game.note)
                    .font(.callout).lineLimit(1).frame(maxWidth: .infinity)
                if game.mode != .room {
                    Button { game.rotate(-1) } label: { Image(systemName: "arrow.counterclockwise") }
                    Button { game.rotate(1) } label: { Image(systemName: "arrow.clockwise") }
                }
                if game.mode == .land { Button { game.jump() } label: { Image(systemName: "arrow.up") } }
                if !game.freeBuild { Button { crafting.toggle() } label: { Image(systemName: "hammer.fill") } }
                Button { Task { game.save(); await dismissSpace() } } label: { Image(systemName: "xmark") }
                    .accessibilityLabel("Save and leave")
            }
            .buttonBorderShape(.circle)
            if crafting, !game.freeBuild { recipes } else { hotbar }
        }
        .padding(16)
        .frame(width: 640)
        .glassBackgroundEffect()
    }

    private var hotbar: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                ForEach(GameModel.blocks, id: \.self) { block in
                    Button { game.selected = block } label: {
                        VStack(spacing: 2) {
                            if let icon = BlockArt.icon(block) {
                                Image(decorative: icon, scale: 1).resizable().frame(width: 44, height: 44)
                                    .clipShape(RoundedRectangle(cornerRadius: 10))
                            }
                            Text(game.freeBuild ? " " : "\(game.counts[block])").font(.caption2)
                        }
                        .padding(5)
                        .background(game.selected == block ? Color.white.opacity(0.35) : .clear, in: RoundedRectangle(cornerRadius: 14))
                        .opacity(game.freeBuild || game.counts[block] > 0 ? 1 : 0.4)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(String(cString: ll_block_name(Int32(block))))
                }
            }
        }
    }

    private var recipes: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 10) {
                ForEach(0..<Int(ll_recipe_count()), id: \.self) { index in
                    if let recipe = ll_recipe(Int32(index))?.pointee {
                        Button { game.craft(index) } label: {
                            VStack(spacing: 2) {
                                Text(String(cString: recipe.name)).font(.callout).bold()
                                Text(needs(recipe)).font(.caption2)
                            }
                        }
                        .disabled(!game.canCraft(index))
                    }
                }
            }
        }
        .frame(height: 76)
    }
    private func needs(_ recipe: LLRecipe) -> String {
        zip([recipe.in_block.0, recipe.in_block.1, recipe.in_block.2], [recipe.in_count.0, recipe.in_count.1, recipe.in_count.2])
            .filter { $0.0 != 0 }.map { "\($0.1) \(String(cString: ll_block_name($0.0)))" }.joined(separator: ", ")
    }
}
