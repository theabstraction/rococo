// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.types.h>
#include <rococo.game.options.h>
#include <rococo.game.options.ex.h>
#include <rococo.functional.h>
#include <rococo.strings.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Game::Options;

namespace Rococo::Game::Options
{
	namespace
	{
		enum class EInquiryType
		{
			Choice,
			Boolean,
			Scalar,
			String
		};

		struct OptionRecord
		{
			cstr name = nullptr;
			EInquiryType type = EInquiryType::Boolean;
			int stringCapacity = 260;
			Function<void(IBoolInquiry&)> inquireBool;
			Function<void(IChoiceInquiry&)> inquireChoice;
			Function<void(IScalarInquiry&)> inquireScalar;
			Function<void(IStringInquiry&)> inquireString;
			Function<void(bool, IGameOptionChangeNotifier&)> selectBool;
			Function<void(cstr, IGameOptionChangeNotifier&)> selectText;
			Function<void(double, IGameOptionChangeNotifier&)> selectScalar;
		};

		struct OptionDatabaseImpl : IOptionDatabaseSupervisor
		{
			virtual ~OptionDatabaseImpl()
			{
			}

			std::vector<OptionRecord> records;

			bool HasInquiry(cstr name) const
			{
				for (const auto& record : records)
				{
					if (Eq(record.name, name))
					{
						return true;
					}
				}

				return false;
			}

			// True when a Set method was registered under this name. Choice, Scalar and String refuse a second Add when this is true
			bool HasSelected(cstr name) const
			{
				for (const auto& record : records)
				{
					if (Eq(record.name, name) && (record.selectBool.IsBound() || record.selectText.IsBound() || record.selectScalar.IsBound()))
					{
						return true;
					}
				}

				return false;
			}


			void AddBoolean(cstr name, const Function<void(IBoolInquiry&)>& inquire, const Function<void(bool value, IGameOptionChangeNotifier& notifier)>& onSelect) override
			{
				if (HasInquiry(name))
				{
					return;
				}

				OptionRecord record;
				record.name = name;
				record.type = EInquiryType::Boolean;
				record.inquireBool = inquire;
				record.selectBool = onSelect;
				records.push_back(record);
			}

			void AddChoice(cstr name, const Function<void(IChoiceInquiry&)>& inquire, const Function<void(cstr value, IGameOptionChangeNotifier& notifier)>& onSelect) override
			{
				if (HasSelected(name))
				{
					return;
				}

				OptionRecord record;
				record.name = name;
				record.type = EInquiryType::Choice;
				record.inquireChoice = inquire;
				record.selectText = onSelect;
				records.push_back(record);
			}

			void AddScalar(cstr name, const Function<void(IScalarInquiry&)>& inquire, const Function<void(double value, IGameOptionChangeNotifier& notifier)>& onSelect) override
			{
				if (HasSelected(name))
				{
					return;
				}

				OptionRecord record;
				record.name = name;
				record.type = EInquiryType::Scalar;
				record.inquireScalar = inquire;
				record.selectScalar = onSelect;
				records.push_back(record);
			}

			void AddString(cstr name, int capacity, const Function<void(IStringInquiry&)>& inquire, const Function<void(cstr value, IGameOptionChangeNotifier& notifier)>& onSelect) override
			{
				if (HasSelected(name))
				{
					return;
				}

				OptionRecord record;
				record.name = name;
				record.type = EInquiryType::String;
				record.stringCapacity = capacity;
				record.inquireString = inquire;
				record.selectText = onSelect;
				records.push_back(record);
			}

			void Build(IGameOptionsBuilder& builder) override
			{
				for (auto& record : records)
				{
					switch (record.type)
					{
					case EInquiryType::Boolean:
					{
						auto& inquiry = builder.AddBool(record.name);
						record.inquireBool.Invoke(inquiry);
						break;
					}
					case EInquiryType::Choice:
					{
						auto& inquiry = builder.AddChoice(record.name);
						record.inquireChoice.Invoke(inquiry);
						break;
					}
					case EInquiryType::Scalar:
					{
						auto& inquiry = builder.AddScalar(record.name);
						record.inquireScalar.Invoke(inquiry);
						break;
					}
					case EInquiryType::String:
					{
						auto& inquiry = builder.AddString(record.name, record.stringCapacity);
						record.inquireString.Invoke(inquiry);
						break;
					}
					}
				}
			}

			void Refresh(IGameOptionsBuilder& builder) override
			{
				for (auto& record : records)
				{
					switch (record.type)
					{
					case EInquiryType::Boolean:
					{
						auto& inquiry = builder.GetBool(record.name);
						record.inquireBool.Invoke(inquiry);
						break;
					}
					case EInquiryType::Choice:
					{
						auto& inquiry = builder.GetChoice(record.name);
						record.inquireChoice.Invoke(inquiry);
						break;
					}
					case EInquiryType::Scalar:
					{
						auto& inquiry = builder.GetScalar(record.name);
						record.inquireScalar.Invoke(inquiry);
						break;
					}
					case EInquiryType::String:
					{
						auto& inquiry = builder.GetString(record.name);
						record.inquireString.Invoke(inquiry);
						break;
					}
					}
				}
			}

			void Invoke(cstr name, cstr choice, IGameOptionChangeNotifier& requirements) override
			{
				for (auto& record : records)
				{
					if (Eq(record.name, name) && record.selectText.IsBound() && (record.type == EInquiryType::Choice || record.type == EInquiryType::String))
					{
						record.selectText.Invoke(choice, requirements);
						break;
					}
				}
			}

			void Invoke(cstr name, bool boolValue, IGameOptionChangeNotifier& requirements) override
			{
				for (auto& record : records)
				{
					if (Eq(record.name, name) && record.type == EInquiryType::Boolean && record.selectBool.IsBound())
					{
						record.selectBool.Invoke(boolValue, requirements);
						break;
					}
				}
			}

			void Invoke(cstr name, double scalarValue, IGameOptionChangeNotifier& requirements) override
			{
				for (auto& record : records)
				{
					if (Eq(record.name, name) && record.type == EInquiryType::Scalar && record.selectScalar.IsBound())
					{
						record.selectScalar.Invoke(scalarValue, requirements);
						break;
					}
				}
			}

			void Free() override
			{
				delete this;
			}
		};
	}

	ROCOCO_API IOptionDatabaseSupervisor* CreateOptionDatabase()
	{
		return new OptionDatabaseImpl();
	}
}
