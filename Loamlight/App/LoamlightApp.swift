import SwiftUI

@main
struct LoamlightApp: App {
    @State private var game = GameModel()

    var body: some Scene {
        WindowGroup(id: "menu") {
            MenuView().environment(game)
        }
        .defaultSize(width: 760, height: 620)

        ImmersiveSpace(id: "world") {
            PlayView().environment(game)
        }
        .immersionStyle(selection: $game.immersion, in: .mixed, .full)
    }
}

struct MenuView: View {
    @Environment(GameModel.self) private var game
    @Environment(\.openImmersiveSpace) private var openSpace
    @Environment(\.dismissImmersiveSpace) private var dismissSpace
    @Environment(\.dismissWindow) private var dismissWindow
    @Environment(\.scenePhase) private var phase
    @State private var freeBuild = false
    @State private var busy = false
    @State private var confirmReset: PlayMode?

    var body: some View {
        VStack(spacing: 22) {
            VStack(spacing: 4) {
                Text("Loamlight").font(.extraLargeTitle)
                Text("Dig, build and keep a light on.").foregroundStyle(.secondary)
            }
            HStack(alignment: .top, spacing: 16) {
                ForEach(PlayMode.allCases) { mode in card(mode) }
            }
            Toggle("Free build: every block, no danger", isOn: $freeBuild)
                .frame(maxWidth: 420)
                .disabled(game.playing)
            if game.playing {
                Button("Save and leave") { Task { await leave() } }
            } else {
                Text("Quick pinch places a block. Pinch and hold digs.")
                    .font(.callout).foregroundStyle(.secondary)
            }
            if let error = game.errorText { Text(error).foregroundStyle(.orange).font(.callout) }
        }
        .padding(32)
        .confirmationDialog("Start this world over? Everything built in it is lost.",
                            isPresented: Binding(get: { confirmReset != nil }, set: { if !$0 { confirmReset = nil } }),
                            titleVisibility: .visible) {
            Button("Start over", role: .destructive) {
                if let mode = confirmReset { Task { await start(mode, fresh: true) } }
            }
        }
        .onChange(of: phase) { _, now in if now == .background { game.save() } }
        .task {
            // Launching with "-demo land" (or room / island) opens a world directly; used by the automatic build check.
            if let raw = UserDefaults.standard.string(forKey: "demo"), let mode = PlayMode(rawValue: raw), !game.playing {
                freeBuild = mode == .room
                await start(mode, fresh: true)
            }
        }
    }

    private func card(_ mode: PlayMode) -> some View {
        VStack(spacing: 10) {
            Image(systemName: mode.symbol).font(.system(size: 40)).frame(height: 52)
            Text(mode.title).font(.title3).bold()
            Text(mode.blurb).font(.caption).foregroundStyle(.secondary)
                .multilineTextAlignment(.center).frame(height: 54, alignment: .top)
            Button(game.hasSave(mode) ? "Continue" : "Play") { Task { await start(mode, fresh: false) } }
                .buttonStyle(.borderedProminent)
            Button("Start over") { confirmReset = mode }
                .font(.caption).opacity(game.hasSave(mode) ? 1 : 0).disabled(!game.hasSave(mode))
        }
        .padding(16).frame(width: 210)
        .background(.thinMaterial, in: RoundedRectangle(cornerRadius: 24))
        .disabled(busy || game.playing)
    }

    private func start(_ mode: PlayMode, fresh: Bool) async {
        guard !busy, !game.playing else { return }
        busy = true
        defer { busy = false }
        game.prepare(mode, fresh: fresh, freeBuild: freeBuild)
        if case .opened = await openSpace(id: "world") {
            dismissWindow(id: "menu")       // out of the way while playing; it returns when you leave
            return
        }
        game.leave()
        game.errorText = "The world could not open. Close other apps and try again."
    }
    private func leave() async {
        game.save()
        await dismissSpace()
        game.leave()
    }
}
