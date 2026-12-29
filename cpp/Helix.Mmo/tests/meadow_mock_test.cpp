#include "../samples/MeadowMock.h"
#include <algorithm>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace
{
	using namespace helix::meadow::mock;
	void Check(bool ok,const char* why) { if (!ok) throw std::runtime_error(why); }

	std::vector<int> Step(World& w, std::initializer_list<Command> input)
	{
		const auto actions = w.Prepare(input);
		std::vector<int> result;
		for (Id i=0; i<actions.size(); ++i) result.push_back(w.Execute(i));
		return result;
	}

	void Rules()
	{
		using enum Kind;
		World w({Scene::Hunting,8,71,4});
		Check(Step(w,{{Move,0,0,1,0},{Move,0,0,0,-1}})==std::vector<int>{0,1},"occupied origin");
		Check(Step(w,{{Move,0,0,1,0},{Move,1,0,0,-1}})==std::vector<int>{1,0},"destination contention");
		Check(Step(w,{{Loot,0,0},{Loot,1,0}})==std::vector<int>{1,0},"double loot");
		Check(w.Inspect().bags[0].items==4 && w.Inspect().bags[1].items==3,"loot ownership");
		Check(Step(w,{{Trade,1,2},{Trade,1,2},{Trade,1,2}})==std::vector<int>{1,1,1},"trade");
		const auto before=w.Inspect().bags;
		Check(!Step(w,{{Trade,1,2}})[0] && w.Inspect().bags==before,"partial trade");
		Check(Step(w,{{Guild,2},{Party,3}})==std::vector<int>{1,1},"contributions");
		Check(w.Inspect().guilds[0]==3 && w.Inspect().parties[0]==1,"pool ownership");
		Check(Step(w,{{Loot,1,0}})[0],"drop cooldown");
		const auto tick=w.Inspect().tick;
		bool failed=false;
		try { Step(w,{{Attack,0,999}}); } catch (const std::invalid_argument&) { failed=true; }
		Check(failed && w.Inspect().tick==tick,"invalid input changed tick");

		World war({Scene::War,32,72,8});
		Check(Step(war,{{Effect,4,4},{Effect,4,0},{Attack,0,4}})==std::vector<int>{1,1,1},"effects");
		Check(war.Inspect().actors[4].hp==98,"damage under effects");
		Step(war,{}); Step(war,{});
		Check(Step(war,{{Attack,0,4}})[0] && war.Inspect().actors[4].hp==88,"expiration");
		Command area[]={{Area,4}};
		auto action=war.Prepare(area).front();
		Check(action.targets.size()==6 && action.keys.size()==7,"area keys");
		Check(war.Execute(0),"area damage");
		for (auto i : action.targets) Check(war.Inspect().actors[i].hp==93,"area target");
		auto bot=war.Inspect().actors[32];
		Check(Step(war,{{Think,32}})[0] && war.Inspect().actors[32]!=bot,"AI pursuit");
		std::vector<Command> hits(11,Command{Attack,0,4});
		war.Prepare(hits);
		for (Id i=0;i<9;++i) Check(war.Execute(i),"live target");
		Check(!war.Execute(9) && !war.Execute(10) && !war.Inspect().actors[4].hp,"dead target recheck");
	}

	void Replay(Scene scene)
	{
		const Settings settings{scene,128,123,42};
		World serial(settings), graph(settings);
		auto scheduler=helix::tasks::CreateScheduler({4,0,1024});
		for (int tick=0;tick<12;++tick)
		{
			const auto input=serial.Generate(400);
			Check(input==graph.Generate(400),"input repeatability");
			Mix counts{};
			for (const auto& c : input) ++counts[Id(c.kind)];
			for (Id i=0;i<counts.size();++i) Check(counts[i]==4*DefaultMix[i],"wrong mix");
			serial.Prepare(input);
			const auto actions=graph.Prepare(input);
			std::vector<int> actual(input.size()), expected(input.size());
			std::vector<std::future<void>> pending;
			pending.reserve(input.size());
			for (Id i=0;i<input.size();++i)
			{
				expected[i]=serial.Execute(i);
				const auto& keys=actions[i].keys;
				Check(!keys.empty() && std::is_sorted(keys.begin(),keys.end()) &&
					std::adjacent_find(keys.begin(),keys.end())==keys.end(),"key order");
				for (auto key:keys) Check(key.scope==settings.scope,"scope");
			}
			for (Id i=0;i<input.size();++i)
			{
				auto job=scheduler->TrySubmit(helix::tasks::Exclusive{actions[i].keys},
					[&,i] { actual[i]=graph.Execute(i); });
				if (!job.valid()) { for (auto& j : pending) j.wait(); throw std::runtime_error("submit"); }
				pending.push_back(std::move(job));
			}
			for (auto& j : pending) j.wait();
			for (auto& j : pending) j.get();
			Check(actual==expected && serial.Inspect()==graph.Inspect(),"model mismatch");
			const auto& state=serial.Inspect();
			std::uint64_t money=0;
			for (const auto& b:state.bags) money+=b.gold;
			for (auto n:state.parties) money+=n;
			for (auto n:state.guilds) money+=n;
			Check(money==settings.players*100,"gold conservation");
		}
	}
}
int main()
{
	try
	{
		Rules();
		for (auto scene : {Scene::Hunting,Scene::Town,Scene::Raid,Scene::War}) Replay(scene);
		std::cout<<"PASS Meadow mock rules, resource order and serial replay\n";
		return 0;
	}
	catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
