#include <rococo.mplat.h>
#include <rococo.io.h>
#include <rococo.dolls.h>
#include "rococo.mplat.dolls.h"

using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Dolls
{
	namespace Impl
	{
		struct DollHouseImpl : IDollHouseSupervisor, IDollHouse
		{
			IRenderer& renderer;
			IDollLoader& dollLoader;
			AutoFree<IExpandingBuffer> dollBuffer;

			DollHouseImpl(IRenderer& _renderer, IDollLoader& _dollLoader) : renderer(_renderer), dollLoader(_dollLoader)
			{
				dollBuffer = CreateExpandingBuffer(32_megabytes);
			}

			void Free() override
			{
				delete this;
			}

			IDollHouse& Interop() override
			{
				return *this;
			}

			// Creates a rendering mesh associated with the model on the GPU
			void MapToRenderer(const IDollModel& model)
			{
				// TODO
			}

			void AppendDollModelName(IStringPopulator& populator, IdDollModel id) override
			{
				if (!id)
				{
					Throw(0, "IDollHouse.AppendDollModelName: Invalid doll id = 0");
				}

				auto* model = dollLoader.Find(id);
				populator.Populate(model->Name());
			}

			IdDollModel LoadDoll(const fstring& pingPath) override
			{
				U8FilePath sysPath;
				renderer.Installation().ConvertPingPathToSysPath(pingPath, OUT sysPath);

				U8FilePath canPath; // The cannonical path
				renderer.Installation().ConvertSysPathToPingPath(sysPath, OUT canPath);

				auto* existingDoll = dollLoader.Find(canPath);
				if (!existingDoll)
				{
					renderer.Installation().LoadResource(canPath, *dollBuffer, 256_megabytes);

					fstring s_expression = { (cstr)dollBuffer->GetData(), (int32)dollBuffer->Length() };

					auto& doll = dollLoader.LoadFromSExprString(s_expression, canPath,
						[this](const IDollModel& model)
						{
							MapToRenderer(model);
						}
					);

					return doll.Id();
				}
				else
				{
					return existingDoll->Id();
				}
			}
		};
	}

	IDollHouseSupervisor* CreateDollHouse(IRenderer& renderer, IDollLoader& dollLoader)
	{
		return new Impl::DollHouseImpl(renderer, dollLoader);
	}
}