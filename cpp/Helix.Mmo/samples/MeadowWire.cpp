#include "Meadow.h"
#include "helix_meadow.pb.h"
#include <string_view>

namespace helix::meadow
{
	std::string HandleAction(World& world, EntityId actor, std::string_view payload)
	{
		wire::Request cmd;
		wire::Response result;
		result.set_version(1);
		result.set_status(3);
		if (payload.size() <= 256 && cmd.ParseFromArray(payload.data(), static_cast<int>(payload.size())))
		{
			result.set_request_id(cmd.request_id());
			if (cmd.version() == 1 && cmd.request_id())
			{
				if (cmd.has_burst()) { result.set_status(world.QueueBurst(actor) ? 1 : 2); }
				if (cmd.has_recover()) { result.set_status(world.QueueRecover(actor) ? 1 : 2); }
				if (cmd.has_radar())
				{
					auto scan = world.Radar(actor);
					if (!scan.tick) { result.set_status(4); }
					else
					{
						auto* reply = result.mutable_nearby();
						reply->set_tick(scan.tick);
						reply->set_population(static_cast<std::uint32_t>(scan.population));
						for (auto& bot : scan.bots)
						{
							auto* b = reply->add_bots();
							b->set_id(bot.state.id);
							b->set_x(bot.state.position.x);
							b->set_z(bot.state.position.z);
							b->set_hp(bot.state.health);
							b->set_action(bot.action);
						}
					}
				}
			}
		}
		return "HMA1" + result.SerializeAsString();
	}
}
