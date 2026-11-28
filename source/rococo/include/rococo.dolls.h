#pragma once
#include <rococo.types.h>

#ifndef ROCOCO_DOLLS_API
# define ROCOCO_DOLLS_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls
{
	ROCOCO_ID(IdDollModel, int32, 0);

	ROCOCO_INTERFACE IDollModel
	{
		virtual IdDollModel Id() = 0;
	};

	ROCOCO_INTERFACE IDollModelSupervisor: IDollModel
	{
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IDollLoader
	{
		virtual IDollModel& LoadFromSExprString(fstring s_expression, cstr sourceName) = 0;

		// Attempts to find the model with the given id. If zero is supplied, returns nullptr. 
		// Otherwise returns the doll, throwing if the id is out of bounds altogether
		virtual IDollModel* Find(IdDollModel id) = 0;

		// Attempts to find the model with the given source name. If blank is supplied, throws
		// Otherwise returns the doll or null if no match
		virtual IDollModel* Find(cstr sourceName) = 0;
	};

	ROCOCO_INTERFACE IDollLoaderSupervisor : IDollLoader
	{
		virtual void Free() = 0;
	};

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader();
}