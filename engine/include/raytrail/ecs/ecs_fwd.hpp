#pragma once

// Raytrail's entity-component system is mini-ecs (vendor/mini-ecs), a library
// of its own whose namespace is `me`. Raytrail names its types after itself:
// raytrail::Registry, raytrail::Entity and raytrail::entity (entity ids, null).
// This header only declares them, for headers that need no more than the
// names; ecs.hpp brings the definitions.

namespace me {
	class Registry;
	class Entity;
	namespace entity {}
}

namespace raytrail {
	using me::Registry;
	using me::Entity;
	namespace entity = me::entity;
}
