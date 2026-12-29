#include "MeadowMock.h"
#include "../src/SpatialIndex.h"
#include <algorithm>
#include <numeric>
#include <random>
#include <stdexcept>

namespace helix::meadow::mock
{
	namespace
	{
		Id GroupSize(Scene scene)
		{
			switch (scene)
			{
			case Scene::Hunting: return 8;
			case Scene::Town: return 24;
			case Scene::Raid: return 64;
			case Scene::War: return 32;
			}
			throw std::invalid_argument("unknown mock scene");
		}
		int Distance(int x, int z, int otherX, int otherZ)
		{
			// Manhattan distance, in metres.
			return std::abs(x-otherX) + std::abs(z-otherZ);
		}
		int Distance(const Actor& a, const Actor& b) { return Distance(a.x,a.z,b.x,b.z); }
		bool Hostile(const Actor& a, const Actor& b) { return a.faction != b.faction; }
	}

	World::World(Settings settings) : _settings(settings), _groupSize(GroupSize(settings.scene))
	{
		const auto n = settings.players;
		if (n < 2 || n > 1000000 || !settings.scope ||
			std::accumulate(settings.mix.begin(),settings.mix.end(),std::uint64_t{0}) != 100)
			throw std::invalid_argument("invalid population, world or mix");
		const auto groups = (n+_groupSize-1)/_groupSize;
		_state.bags.resize(n);
		_state.parties.resize(PartyOf(n-1)+1);
		_state.guilds.resize(GuildOf(n-1)+1);
		for (Id i=0; i<groups; ++i)
			_state.drops.push_back({int(i%128)*80, int(i/128)*80});
		for (Id i=0; i<n; ++i)
		{
			const auto& home = _state.drops[i/_groupSize];
			const auto slot = i%_groupSize;
			const unsigned faction = settings.scene == Scene::War ? unsigned((slot/4)%2) : 0;
			_state.actors.push_back({home.x + int(slot%8)-4, home.z + int(slot/8)-4, 100, faction});
		}
		for (const auto& home : _state.drops)
			_state.actors.push_back({home.x, home.z+5, settings.scene==Scene::Raid ? 50000 : 1200, 2});
	}

	std::vector<Command> World::Generate(Id count) const
	{
		// Shuffle a full deck per 100 commands, independent of worker timing.
		std::seed_seq seed{_settings.seed, std::uint32_t(_state.tick), std::uint32_t(_state.tick>>32)};
		std::mt19937 rng(seed);
		std::array<Kind,100> deck;
		auto pos = deck.begin();
		for (Id i=0; i<_settings.mix.size(); ++i) pos = std::fill_n(pos,_settings.mix[i],Kind(i));
		std::vector<Command> out;
		out.reserve(count);
		const Id n = _settings.players;
		for (Id i=0; i<count; ++i)
		{
			if (i%100==0) std::shuffle(deck.begin(),deck.end(),rng);
			const auto kind = deck[i%100];
			const Id who = rng()%n, group = who/_groupSize;
			const Id start = group*_groupSize, size = std::min(_groupSize,n-start);
			const Id peer = size>1 ? start+(who-start+1)%size : who-1;
			const Id monster = n+group;
			Command c{kind, who};
			switch (kind)
			{
			case Kind::Move:
				c.dx = (rng()%2) ? 1 : -1;
				if (rng()%2) std::swap(c.dx,c.dz);
				break;
			case Kind::Attack:
				c.target = _settings.scene==Scene::War && (who^4u)<n ? (who^4u) : monster;
				break;
			case Kind::Think: c.actor=monster; break;
			case Kind::Loot: c.target=group; break;
			case Kind::Effect: c.target=(rng()%2) ? who : monster; break;
			case Kind::Trade: c.target=peer; break;
			default: break;
			}
			out.push_back(c);
		}
		return out;
	}

	std::span<const Action> World::Prepare(std::span<const Command> input)
	{
		const auto n = _settings.players;
		for (const auto& c : input)
		{
			if (Id(c.kind)>=Id(Kind::Count) || c.actor>=_state.actors.size() ||
				(c.actor>=n) != (c.kind==Kind::Think) ||
				((c.kind==Kind::Attack || c.kind==Kind::Effect) && c.target>=_state.actors.size()) ||
				(c.kind==Kind::Trade && (c.target>=n || c.actor==c.target)) ||
				(c.kind==Kind::Loot && c.target>=_state.drops.size()) ||
				(c.kind==Kind::Move && (c.dx < -1 || c.dx > 1 || c.dz < -1 || c.dz > 1 ||
					(c.dx==0)==(c.dz==0))))
				throw std::invalid_argument("invalid mock command");
		}
		_prior = _state.actors;
		_occupied.clear();
		std::vector<mmo::EntityState> entities;
		entities.reserve(_prior.size());
		for (Id i=0; i<_prior.size(); ++i)
		{
			const auto& a = _prior[i];
			if (a.hp>0) _occupied.emplace(std::pair{a.x,a.z},true);
			entities.push_back({i+1,{double(a.x),0,double(a.z)},a.hp});
		}
		mmo::detail::SpatialIndex grid(16);
		grid.Build(entities);
		std::vector<Action> actions;
		actions.reserve(input.size());
		for (const auto& c : input)
		{
			auto& act = actions.emplace_back(Action{c,{},{}});
			auto key = [&](Object kind,Id id) { act.keys.push_back({std::uint64_t(kind),id,_settings.scope}); };
			auto target = [&](Id id) { act.targets.push_back(id); key(Object::Actor,id); };
			key(Object::Actor,c.actor);
			switch (c.kind)
			{
			case Kind::Attack:
			case Kind::Effect: target(c.target); break;
			case Kind::Area:
			case Kind::Think:
			{
				const auto limit = c.kind==Kind::Area ? 8 : 16;
				const auto& a = _prior[c.actor];
				auto near = grid.Query(entities,entities[c.actor].position,limit);
				std::erase_if(near,[&](Id i) { return _prior[i].hp<=0 || !Hostile(a,_prior[i]) ||
					Distance(a,_prior[i])>limit; });
				const Id take = std::min<Id>(near.size(),c.kind==Kind::Area ? 6 : 1);
				std::partial_sort(near.begin(),near.begin()+take,near.end(),[&](Id x,Id y) {
					return std::pair{Distance(a,_prior[x]),x} < std::pair{Distance(a,_prior[y]),y};
				});
				for (Id i=0;i<take;++i) target(near[i]);
				break;
			}
			case Kind::Loot: key(Object::Inventory,c.actor); key(Object::Drop,c.target); break;
			case Kind::Party: key(Object::Inventory,c.actor); key(Object::Party,PartyOf(c.actor)); break;
			case Kind::Guild: key(Object::Inventory,c.actor); key(Object::Guild,GuildOf(c.actor)); break;
			case Kind::Trade:
				target(c.target);
				key(Object::Inventory,c.actor);
				key(Object::Inventory,c.target);
				break;
			default: break;
			}
			// Reserve possible destinations without mutating the map on workers.
			auto claim = [&](int dx,int dz)
			{
				const int x=_prior[c.actor].x+dx, z=_prior[c.actor].z+dz;
				_occupied.try_emplace({x,z},false);
				act.keys.push_back({std::uint64_t(Object::Cell),
					(std::uint64_t(std::uint32_t(x))<<32) | std::uint32_t(z),_settings.scope});
			};
			if (c.kind==Kind::Move) claim(c.dx,c.dz);
			if (c.kind==Kind::Think && !act.targets.empty())
			{
				claim(1,0); claim(-1,0); claim(0,1); claim(0,-1);
			}
			std::sort(act.keys.begin(),act.keys.end());
			act.keys.erase(std::unique(act.keys.begin(),act.keys.end()),act.keys.end());
		}
		_actions.swap(actions);
		++_state.tick;
		return _actions;
	}

	bool World::Execute(Id index)
	{
		const auto& act = _actions.at(index);
		const auto& c = act.request;
		auto& a = _state.actors[c.actor];
		if (a.hp<=0) return false;
		const auto now = _state.tick;
		auto move = [&](int dx,int dz)
		{
			const auto x = a.x+dx, z = a.z+dz;
			if (a.x!=_prior[c.actor].x || a.z!=_prior[c.actor].z) return false;
			if (std::abs(x)>2000000 || std::abs(z)>2000000) return false;
			auto& occupied = _occupied.at({x,z});
			if (occupied) return false;
			occupied=true;
			a.x=x; a.z=z;
			return true;
		};
		auto hit = [&](Id id,int range,int power)
		{
			auto& t = _state.actors[id];
			if (t.hp<=0 || !Hostile(a,t) || Distance(a,t)>range) return false;
			if (a.weakenUntil>now) power/=2;
			if (t.shieldUntil>now) power/=2;
			t.hp = std::max(0,t.hp-std::max(1,power));
			return true;
		};
		switch (c.kind)
		{
		case Kind::Move: return move(c.dx,c.dz);
		case Kind::Attack: return hit(c.target,16,10);
		case Kind::Area:
		{
			bool any=false;
			for (Id id : act.targets) any |= hit(id,8,7);
			return any;
		}
		case Kind::Think:
		{
			if (act.targets.empty()) return false;
			const auto& t = _state.actors[act.targets.front()];
			if (t.hp<=0 || Distance(a,t)>16) return false;
			if (Distance(a,t)<=2) return hit(act.targets.front(),2,6);
			if (a.x!=t.x && move(a.x<t.x ? 1 : -1,0)) return true;
			return a.z!=t.z && move(0,a.z<t.z ? 1 : -1);
		}
		case Kind::Effect:
		{
			auto& t = _state.actors[c.target];
			if (t.hp<=0 || Distance(a,t)>16) return false;
			(Hostile(a,t) ? t.weakenUntil : t.shieldUntil) = now+3;
			return true;
		}
		case Kind::Loot:
		{
			auto& drop = _state.drops[c.target];
			if (drop.readyAt>now || Distance(a.x,a.z,drop.x,drop.z)>10) return false;
			drop.readyAt=now+4;
			++_state.bags[c.actor].items;
			return true;
		}
		case Kind::Party:
		case Kind::Guild:
		{
			auto& bag = _state.bags[c.actor];
			const bool party = c.kind==Kind::Party;
			auto& pool = party ? _state.parties[PartyOf(c.actor)] : _state.guilds[GuildOf(c.actor)];
			const unsigned amount = party ? 1 : 3;
			if (bag.gold<amount) return false;
			bag.gold-=amount;
			pool+=amount;
			return true;
		}
		case Kind::Trade:
		{
			const auto& other = _state.actors[c.target];
			auto& seller = _state.bags[c.actor];
			auto& buyer = _state.bags[c.target];
			if (other.hp<=0 || Distance(a,other)>12 || !seller.items || buyer.gold<5) return false;
			--seller.items; ++buyer.items;
			buyer.gold-=5; seller.gold+=5;
			return true;
		}
		default: return false;
		}
	}
}
