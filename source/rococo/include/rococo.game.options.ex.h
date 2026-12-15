// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.game.options.h>
#include <rococo.functional.h>

namespace Rococo::Game::Options
{
	// The type-erased database of an IGameOptions implementor. CreateOptionDatabase returns one.
	// OptionDatabase<T> is a thin owner that binds T's Get and Set methods to this interface.
	ROCOCO_INTERFACE IOptionDatabaseSupervisor : IOptionDatabase
	{
		virtual void AddBoolean(cstr name, const Function<void(IBoolInquiry&)>& inquire, const Function<void(bool value, IGameOptionChangeNotifier& notifier)>& onSelect) = 0;
		virtual void AddChoice(cstr name, const Function<void(IChoiceInquiry&)>& inquire, const Function<void(cstr value, IGameOptionChangeNotifier& notifier)>& onSelect) = 0;
		virtual void AddScalar(cstr name, const Function<void(IScalarInquiry&)>& inquire, const Function<void(double value, IGameOptionChangeNotifier& notifier)>& onSelect) = 0;
		virtual void AddString(cstr name, int capacity, const Function<void(IStringInquiry&)>& inquire, const Function<void(cstr value, IGameOptionChangeNotifier& notifier)>& onSelect) = 0;

		virtual void Build(IGameOptionsBuilder& builder) = 0;
		virtual void Refresh(IGameOptionsBuilder& builder) = 0;
		virtual void Free() = 0;
	};

	ROCOCO_API IOptionDatabaseSupervisor* CreateOptionDatabase();

	// Binds the Get and Set methods of T, typically the IGameOptions implementor that owns the database, to a type-erased IOptionDatabaseSupervisor
	template<class T>
	struct OptionDatabase : IOptionDatabase
	{
		T& owner;
		AutoFree<IOptionDatabaseSupervisor> db;

		OptionDatabase(T& _owner) : owner(_owner), db(CreateOptionDatabase())
		{
		}

		void AddOption(cstr name, void (T::* inquire)(IBoolInquiry&), void (T::* onSelect)(bool value, IGameOptionChangeNotifier& notifier))
		{
			Function<void(bool, IGameOptionChangeNotifier&)> selectFn;
			if (onSelect)
			{
				selectFn = Function<void(bool, IGameOptionChangeNotifier&)>([this, onSelect](bool value, IGameOptionChangeNotifier& notifier)
				{
					(owner.*onSelect)(value, notifier);
				});
			}

			db->AddBoolean(
				name,
				[this, inquire](IBoolInquiry& inquiry) { (owner.*inquire)(inquiry); },
				selectFn
			);
		}

		void AddOption(cstr name, void (T::* inquire)(IChoiceInquiry&), void (T::* onSelect)(cstr value, IGameOptionChangeNotifier& notifier))
		{
			Function<void(cstr, IGameOptionChangeNotifier&)> selectFn;
			if (onSelect)
			{
				selectFn = Function<void(cstr, IGameOptionChangeNotifier&)>([this, onSelect](cstr value, IGameOptionChangeNotifier& notifier)
				{
					(owner.*onSelect)(value, notifier);
				});
			}

			db->AddChoice(
				name,
				[this, inquire](IChoiceInquiry& inquiry) { (owner.*inquire)(inquiry); },
				selectFn
			);
		}

		void AddOption(cstr name, void (T::* inquire)(IScalarInquiry&), void (T::* onSelect)(double value, IGameOptionChangeNotifier& notifier))
		{
			Function<void(double, IGameOptionChangeNotifier&)> selectFn;
			if (onSelect)
			{
				selectFn = Function<void(double, IGameOptionChangeNotifier&)>([this, onSelect](double value, IGameOptionChangeNotifier& notifier)
				{
					(owner.*onSelect)(value, notifier);
				});
			}

			db->AddScalar(
				name,
				[this, inquire](IScalarInquiry& inquiry) { (owner.*inquire)(inquiry); },
				selectFn
			);
		}

		void AddOption(cstr name, int capacity, void (T::* inquire)(IStringInquiry&), void (T::* onSelect)(cstr value, IGameOptionChangeNotifier& notifier))
		{
			Function<void(cstr, IGameOptionChangeNotifier&)> selectFn;
			if (onSelect)
			{
				selectFn = Function<void(cstr, IGameOptionChangeNotifier&)>([this, onSelect](cstr value, IGameOptionChangeNotifier& notifier)
				{
					(owner.*onSelect)(value, notifier);
				});
			}

			db->AddString(
				name,
				capacity,
				[this, inquire](IStringInquiry& inquiry) { (owner.*inquire)(inquiry); },
				selectFn
			);
		}

		void Build(IGameOptionsBuilder& builder)
		{
			db->Build(builder);
		}

		void Refresh(IGameOptionsBuilder& builder)
		{
			db->Refresh(builder);
		}

		void Invoke(cstr name, cstr choice, IGameOptionChangeNotifier& requirements) override
		{
			db->Invoke(name, choice, requirements);
		}

		void Invoke(cstr name, bool boolValue, IGameOptionChangeNotifier& requirements) override
		{
			db->Invoke(name, boolValue, requirements);
		}

		void Invoke(cstr name, double scalarValue, IGameOptionChangeNotifier& requirements) override
		{
			db->Invoke(name, scalarValue, requirements);
		}
	};
}

#define ADD_GAME_OPTIONS(DATABASE, IMPLEMENTOR, FUNCTION_SUFFIX) DATABASE.AddOption(#FUNCTION_SUFFIX, &IMPLEMENTOR::Get##FUNCTION_SUFFIX, &IMPLEMENTOR::Set##FUNCTION_SUFFIX);
#define ADD_GAME_OPTIONS_STRING(DATABASE, IMPLEMENTOR, FUNCTION_SUFFIX, CAPACITY) DATABASE.AddOption(#FUNCTION_SUFFIX, CAPACITY, &IMPLEMENTOR::Get##FUNCTION_SUFFIX, &IMPLEMENTOR::Set##FUNCTION_SUFFIX);
