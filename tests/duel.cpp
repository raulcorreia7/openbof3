#include "../app/crossing.hpp"
#include <engine/render_headless.hpp>
#include <stdexcept>

using namespace reborn;
using namespace std::chrono_literals;

void check(bool ok, const char* message) {
	if (!ok) throw std::runtime_error(message);
}

int main() {
	auto duel = app::crossing();
	check(duel.act(0ms) && duel.busy(1199ms) && !duel.busy(1200ms), "two actions");
	const auto resolved = duel.state();
	check(!duel.act(500ms), "double input");
	const auto view = presentation::viewport({1},4,3);
	auto image = [&](ui::Duel::Time time, bool reduced) {
		auto scene = presentation::compose({}, view.width, view.height);
		duel.draw({scene,view}, time, reduced);
		engine::render::Framebuffer frame(view.width, view.height);
		frame.draw(scene.draws, scene.camera);
		return engine::render::frame_hash(frame);
	};
	check(image(0ms,false) != image(150ms,false), "windup");
	check(image(0ms,true) == image(150ms,true), "motion reduction");
	check(image(200ms,false) != image(200ms,true), "impact effect");
	check(image(199ms,true) != image(200ms,true), "damage at impact");
	check(image(200ms,false) != image(800ms,false), "counterattack");
	check(duel.state() == resolved, "rendering changed battle state");
	check(duel.act(1200ms) && duel.act(2400ms), "next turns");
	check(duel.finished() && duel.busy(2999ms) && !duel.busy(3000ms), "KO cancels reply");
	check(!duel.act(3000ms), "post KO action");
}
