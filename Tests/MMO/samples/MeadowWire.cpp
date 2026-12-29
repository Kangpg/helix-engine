#include "Meadow.h"
#include "helix_meadow.pb.h"
#include <string_view>

namespace helix::meadow
{
	std::string HandleAction(World& world, EntityId actor, std::string_view payload)
	{
		wire::Request request;
		wire::Response result;
		result.set_version(1);
		result.set_status(3);
		if (payload.size() <= 256 && request.ParseFromArray(payload.data(), static_cast<int>(payload.size())))
		{
			result.set_request_id(request.request_id());
			if (request.version() == 1 && request.request_id())
			{
				if (request.has_burst())
				{
					result.set_status(world.QueueBurst(actor) ? 1 : 2);
				}
				if (request.has_recover())
				{
					result.set_status(world.QueueRecover(actor) ? 1 : 2);
				}
				if (request.has_radar())
				{
					auto scan = world.Radar(actor);
					if (!scan.tick)
					{
						result.set_status(4);
					}
					else
					{
						auto* reply = result.mutable_nearby();
						reply->set_tick(scan.tick);
						reply->set_population(static_cast<std::uint32_t>(scan.population));
						for (auto& bot : scan.bots)
						{
							auto* entry = reply->add_bots();
							entry->set_id(bot.state.id);
							entry->set_x(bot.state.position.x);
							entry->set_z(bot.state.position.z);
							entry->set_hp(bot.state.health);
							entry->set_action(bot.action);
						}
					}
				}
			}
		}
		return "HMA1" + result.SerializeAsString();
	}
}
