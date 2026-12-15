/*
	Sexy Scripting Language - Copright(c)2013. Mark Anthony Taylor. All rights reserved.

	https://github.com/theabstraction/rococo

	Email: mark.anthony.taylor@gmail.com

	The Sexy copyright holder is Mark Anthony Taylor, the English author of 'Lazy Bloke Ghosts of Parliament', 'Lazy Bloke in the 35th Century', 'King of the Republic', 'Origin of the Species' 
	

	1. This software is open-source. It can be freely copied, distributed, compiled and the compilation executed.
	
	1.a Modification of the software is not allowed where such modifcations fail to include this exact comment header in each source file, or alter, reduce or extend the Sexy language.
	The purpose of this limitation is to prevent different incompatible versions of the Sexy language emerging. 

	1.b You are allowed to fix bugs and implement performance improvements providing you inform Sexy's copyright owner via email. Such changes may then be incorporated in
	later versions of Sexy without compromising Sexy's copyright license.
	
	2. You are not permitted to copyright derivative versions of the source code. You are free to compile the code into binary libraries and include the binaries in a commercial application. 

	3. THERE IS NO WARRANTY FOR THE PROGRAM, TO THE EXTENT PERMITTED BY APPLICABLE LAW. EXCEPT WHEN OTHERWISE STATED IN WRITING THE COPYRIGHT HOLDERS AND/OR OTHER PARTIES PROVIDE THE PROGRAM 'AS IS' WITHOUT
	WARRANTY OF ANY KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE. THE ENTIRE RISK AS TO THE QUALITY
	AND PERFORMANCE OF THE PROGRAM IS WITH YOU. SHOULD THE PROGRAM PROVE DEFECTIVE, YOU ASSUME THE COST OF ALL NECESSARY SERVICING, REPAIR OR CORRECTION.

	4. IN NO EVENT UNLESS REQUIRED BY APPLICABLE LAW OR AGREED TO IN WRITING WILL ANY COPYRIGHT HOLDER, OR ANY OTHER PARTY WHO MODIFIES AND/OR CONVEYS THE PROGRAM AS PERMITTED ABOVE, BE LIABLE TO YOU FOR
	DAMAGES, INCLUDING ANY GENERAL, SPECIAL, INCIDENTAL OR CONSEQUENTIAL DAMAGES ARISING OUT OF THE USE OR INABILITY TO USE THE PROGRAM (INCLUDING BUT NOT LIMITED TO LOSS OF DATA OR DATA BEING RENDERED
	INACCURATE OR LOSSES SUSTAINED BY YOU OR THIRD PARTIES OR A FAILURE OF THE PROGRAM TO OPERATE WITH ANY OTHER PROGRAMS), EVEN IF SUCH HOLDER OR OTHER PARTY HAS BEEN ADVISED OF THE POSSIBILITY OF
	SUCH DAMAGES.

	5. Any program that distributes this software in source or binary form must include an obvious credit to the the language, its copyright holder, and the language homepage. This must be the case in its
	principal credit screen and its principal readme file.
*/

using namespace Rococo::Variants;

namespace Rococo
{
   namespace Variants
   {
      bool IsAGreaterThanB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, ("Cannot compare two derivative types, No 'greater than' operator defined"));
         case SexyVarType_Int32:
            return a.int32Value > b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value > b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue > b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue > b.doubleValue;
         default:
            Throw(src, ("Cannot compare two values, they are of unknown type"));
         }
      }

      bool IsALessThanB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, ("Cannot compare two derivative types, No 'less than' operator defined"));
         case SexyVarType_Int32:
            return a.int32Value < b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value < b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue < b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue < b.doubleValue;
         default:
            Throw(src, ("Cannot compare two values, they are of unknown type"));
         }
      }

      bool IsAGreaterThanOrEqualToB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, "Cannot compare two derivative types, No 'greater than or equal to' operator defined");
         case SexyVarType_Int32:
            return a.int32Value >= b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value >= b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue >= b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue >= b.doubleValue;
         default:
            Throw(src, "Cannot compare two values, they are of unknown type");
         }
      }

      bool IsALessThanOrEqualToB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, "Cannot compare two derivative types, No 'less than or equal to' operator defined");
         case SexyVarType_Int32:
            return a.int32Value <= b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value <= b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue <= b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue <= b.doubleValue;
         default:
            Throw(src, "Cannot compare two values, they are of unknown type");
         }
      }

      bool IsANotEqualToB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, "Cannot compare two derivative types, No 'not equal to' operator defined");
         case SexyVarType_Int32:
            return a.int32Value != b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value != b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue != b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue != b.doubleValue;
         default:
            Throw(src, "Cannot compare two values, they are of unknown type");
         }
      }

      bool IsAEqualToB(const VariantValue& a, const VariantValue& b, SexyVarType type, cr_sex src)
      {
         switch (type)
         {
         case SexyVarType_Derivative:
            Throw(src, "Cannot compare two derivative types, No 'not equal to' operator defined");
         case SexyVarType_Int32:
            return a.int32Value == b.int32Value;
         case SexyVarType_Int64:
            return a.int64Value == b.int64Value;
         case SexyVarType_Float32:
            return a.floatValue == b.floatValue;
         case SexyVarType_Float64:
            return a.doubleValue == b.doubleValue;
         default:
            Throw(src, ("Cannot compare two values, they are of unknown type"));
         }
      }
   }
}

namespace Rococo
{
   namespace Script
   {
      using namespace Rococo::Variants;

      bool Compare(const VariantValue& a, const VariantValue& b, SexyVarType type, CONDITION op, cr_sex src)
      {
         switch (op)
         {
         case CONDITION_IF_GREATER_THAN:			return IsAGreaterThanB(a, b, type, src);
         case CONDITION_IF_LESS_THAN:			   return IsALessThanB(a, b, type, src);
         case CONDITION_IF_GREATER_OR_EQUAL:		return IsAGreaterThanOrEqualToB(a, b, type, src);
         case CONDITION_IF_LESS_OR_EQUAL:		   return IsALessThanOrEqualToB(a, b, type, src);
         case CONDITION_IF_NOT_EQUAL:			   return IsANotEqualToB(a, b, type, src);
         case CONDITION_IF_EQUAL:				   return IsAEqualToB(a, b, type, src);
         default:
            Throw(src, "Expecting binary boolean operator");
         }
      }

      void CompileBinaryCompareLiteralVsLiteral(CCompileEnvironment& ce, cr_sex parent, cstr leftString, SexyVarType lType, CONDITION op, cstr rightString, SexyVarType rType)
      {
         VariantValue lValue;
         if (Parse::PARSERESULT_GOOD != Parse::TryParse(OUT lValue, lType, leftString))
         {
            Throw(parent, "Cannot parse the left part of the expression: %s", leftString);
         }

         VariantValue rValue;
         if (Parse::PARSERESULT_GOOD != Parse::TryParse(OUT rValue, rType, rightString))
         {
            Throw(parent, "Cannot parse the right part of the expression: %s", rightString);
         }

         VariantValue newLValue, newRValue;
         SexyVarType bestCastType = Variants::GetBestCastType(lType, rType);
         if (Variants::TryRecast(newLValue, lValue, lType, bestCastType))
         {
            if (Variants::TryRecast(newRValue, rValue, rType, bestCastType))
            {
               bool match = Compare(newLValue, newRValue, bestCastType, op, parent);
               VariantValue val;
               val.int32Value = match ? 1 : 0;
               ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, val, BITCOUNT_32);
               return;
            }
         }

         Throw(parent, ("Not implemented"));
      }

      enum LOGICAL_OP
      {
         LOGICAL_OP_AND,
         LOGICAL_OP_OR,
         LOGICAL_OP_XOR
      };

      bool Compare(int a, int b, LOGICAL_OP op, cr_sex src)
      {
         switch (op)
         {
         case LOGICAL_OP_AND:		return a != 0 && b != 0;
         case LOGICAL_OP_OR:		return a != 0 || b != 0;
         case LOGICAL_OP_XOR:		return (a != 0 && b == 0) || (a == 0 && b != 0);

         default:
            Throw(src, "Expecting binary boolean operator");
         }
      }

      void CompileBinaryBooleanLiteralVsLiteral(CCompileEnvironment& ce, cr_sex parent, int32 leftValue, LOGICAL_OP op, int32 rightValue)
      {
         bool match = Compare(leftValue, rightValue, op, parent);
         VariantValue val;
         val.int32Value = match ? 1 : 0;
         ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, val, BITCOUNT_32);
      }

      SexyVarType GetAtomicValueAnyNumeric(CCompileEnvironment& ce, cr_sex s, cstr id, int targetRegister)
      {
         SexyVarType type = SexyVarType_Bad;

         if (IsCapital(id[0]))
         {
            IFunctionBuilder& f = MustMatchFunction(ce.Builder.Module(), s, id);
            if (!IsGetAccessor(f) || !IsNumericTypeOrBoolean(f.GetArgumentType(0).VarType()))
            {
               Throw(s, "Expecting variable or single valued function with no inputs, and return type '%s'", Parse::VarTypeName(type));
            }

            type = f.GetArgumentType(0).VarType();
            CompileFunctionCallAndReturnValue(ce, s, f, type, NULL, NULL);

            if (targetRegister > VM::REGISTER_D7)
            {
               ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, targetRegister, GetBitCount(type));
            }
         }
         else if (Eq(id, "true") || Eq(id, "false"))
         {
             return SexyVarType_Bool;
         }
         else if (isdigit(id[0]))
         {
            VariantValue value;
            if (Parse::PARSERESULT_GOOD == Parse::TryParseDecimal(value.int32Value, id))
            {
               ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, value, BITCOUNT_32);
               return SexyVarType_Int32;
            }

            return SexyVarType_Bad;
         }
         else
         {
            NamespaceSplitter splitter(id);
            cstr instance, item;
            if (splitter.SplitTail(instance, item))
            {
               if (IsCapital(item[0]))
               {
                  type = CompileMethodCallWithoutInputAndReturnNumericValue(ce, s, instance, item);
                  if (!IsNumericTypeOrBoolean(type))
                  {
                     Throw(s, "Expecting method returning %s", Parse::VarTypeName(type));
                  }

                  if (targetRegister > VM::REGISTER_D7)
                  {
                     ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, targetRegister, GetBitCount(type));
                  }
               }
               else
               {
                  MemberDef def;
                  if (ce.Builder.TryGetVariableByName(OUT def, id))
                  {
                     ce.Builder.AssignVariableToRegister(id, targetRegister);
                     type = def.ResolvedType->VarType();
                  }
                  else
                  {
                     ThrowTokenNotFound(s, id, ce.Builder.Owner().Name(), "variable");
                  }
               }
            }
            else
            {
               const IStructure* st = ce.Builder.GetVarStructure(id);
               if (st != NULL)
               {
                  ce.Builder.AssignVariableToRegister(id, targetRegister);
                  type = st->VarType();
               }
               else
               {
                   Throw(s, "Could not resolve type %s. Expression expects a number. Error compiling %s", id, ce.Builder.Owner().Name());
               }
            }
         }

         return type;
      }

      bool IsZero(VariantValue value, SexyVarType type)
      {
         BITCOUNT bits = GetBitCount(type);
         if (bits == BITCOUNT_32)
         {
            return (value.int32Value == 0);
         }
         else
         {
            return (value.int64Value == 0);
         }
      }

      void AddBinaryComparison(cr_sex src, VM::IAssembler& assembler, int targetRegister, int sourceRegisterA, int sourceRegisterB, CONDITION op, SexyVarType type)
      {
         switch (type)
         {
         case SexyVarType_Float32:
            assembler.Append_FloatSubtract(sourceRegisterA, sourceRegisterB, VM::FLOATSPEC_SINGLE);
            break;
         case SexyVarType_Float64:
            assembler.Append_FloatSubtract(sourceRegisterA, sourceRegisterB, VM::FLOATSPEC_DOUBLE);
            break;
         case SexyVarType_Int32:
            assembler.Append_IntSubtract(sourceRegisterA, BITCOUNT_32, sourceRegisterB);
            break;
         case SexyVarType_Int64:
            assembler.Append_IntSubtract(sourceRegisterA, BITCOUNT_64, sourceRegisterB);
            break;
         case SexyVarType_Bool:
            assembler.Append_BooleanCompare(sourceRegisterA, sourceRegisterB);
            break;
         default:
            Throw(src, "Cannot find subtraction rule for the given type");
         }

         assembler.Append_SetIf(op, targetRegister, GetBitCount(type));
      }


      void CompileBinaryCompareVariableVsLiteral(CCompileEnvironment& ce, cr_sex parent, cstr leftVarName, CONDITION op, cstr rightString, SexyVarType rType, cr_sex leftVarExpr)
      {
         VariantValue rValue;
         if (Parse::PARSERESULT_GOOD != Parse::TryParse(OUT rValue, rType, rightString))
         {
            Throw(parent, "Cannot parse the right part of the expression: %s", rightString);
         }

         ICodeBuilder& builder = ce.Builder;

         if (IsZero(rValue, rType))
         {
            SexyVarType varLType = GetAtomicValueAnyNumeric(ce, leftVarExpr, leftVarName, VM::REGISTER_D7);

            VariantValue newRValue;
            if (varLType != SexyVarType_Pointer && !Variants::TryRecast(OUT newRValue, IN rValue, rType, varLType))
            {
               Throw(parent, ("Cannot cast RHS to the type of the LHS"));
            }

            builder.Assembler().Append_SetIf(op, VM::REGISTER_D7, GetBitCount(rType));
         }
         else
         {
            SexyVarType varLType = GetAtomicValueAnyNumeric(ce, leftVarExpr, leftVarName, VM::REGISTER_D8);

            VariantValue newRValue;
            if (!Variants::TryRecast(OUT newRValue, IN rValue, rType, varLType))
            {
               Throw(parent, ("Cannot cast RHS to the type of the LHS"));
            }

            builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + 2, newRValue, GetBitCount(varLType));
            AddBinaryComparison(parent, builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, varLType);
         }
      }

      void AddBinaryBoolean(cr_sex src, VM::IAssembler& assembler, int targetRegister, int sourceRegisterA, int sourceRegisterB, LOGICAL_OP op)
      {
         if (targetRegister != sourceRegisterA - 1)
         {
            Throw(src, ("Algorthimic error: Expecting [targetRegister] to be [sourceRegisterA-1]"));
         }

         switch (op)
         {
         case LOGICAL_OP_AND:
            assembler.Append_LogicalAND(sourceRegisterA, BITCOUNT_32, sourceRegisterB);
            break;
         case LOGICAL_OP_OR:
            assembler.Append_LogicalOR(sourceRegisterA, BITCOUNT_32, sourceRegisterB);
            break;
         case LOGICAL_OP_XOR:
            assembler.Append_LogicalXOR(sourceRegisterA, BITCOUNT_32, sourceRegisterB);
            break;
         }
      }

      void CompileBinaryBooleanLiteralVsVariable(CCompileEnvironment& ce, cr_sex parent, int literalValue, LOGICAL_OP op, cr_sex sVariableName)
      {
          VariantValue lValue;
          lValue.int32Value = literalValue;

          cstr variableName = sVariableName.c_str();

          SexyVarType varType = ce.Builder.GetVarType(variableName);
          if (varType == SexyVarType_Bad)
          {
              if (!TryCompileArithmeticExpression(ce, sVariableName, false, SexyVarType_Bool))
              {
                  Throw(sVariableName, "Could not parse %s as either as a literal, a variable or anything else", variableName);
              }

              // Assembly now puts the value in D7
              ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + 1, lValue, BITCOUNT_32);
              AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D7+1, VM::REGISTER_D7, op);
              return;
          }
          else if (varType == SexyVarType_Derivative)
          {
              Throw(parent, ("Cannot compare derived types"));
          }
          else if (varType != SexyVarType_Bool)
          {
              Throw(parent, ("Cannot logically implicitly cast variable to a boolean"));
          }

          ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + 1, lValue, BITCOUNT_32);
          ce.Builder.AssignVariableToRegister(variableName, VM::REGISTER_D7 + 2);
          AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op);
      }

      void CompileBinaryCompareLiteralVsVariable(CCompileEnvironment& ce, cr_sex parent, cstr leftString, SexyVarType lType, CONDITION op, cstr rightVarName)
      {
         VariantValue lValue;
         if (Parse::PARSERESULT_GOOD != Parse::TryParse(OUT lValue, lType, leftString))
         {
            Throw(parent, "Cannot parse the left part of the expression: %s", leftString);
         }

         SexyVarType varRType = ce.Builder.GetVarType(rightVarName);
         if (varRType == SexyVarType_Bad)
         {
            Throw(parent, ("Cannot resolve right hand side as a literal or identifier"));
         }
         else if (varRType == SexyVarType_Derivative)
         {
            Throw(parent, ("Cannot compare derived types"));
         }

         VariantValue newLValue;
         if (!Variants::TryRecast(OUT newLValue, IN lValue, lType, varRType))
         {
            Throw(parent, ("Cannot cast LHS to the type of the RHS"));
         }

         ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + 1, newLValue, GetBitCount(varRType));
         ce.Builder.AssignVariableToRegister(rightVarName, VM::REGISTER_D7 + 2);
         AddBinaryComparison(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, varRType);
      }

      void CompileBinaryCompareAtomicVsCompound(CCompileEnvironment& ce, cr_sex parent, cstr varName, CONDITION op, cr_sex s, bool leftToRight);

	  void CompareObjects(CCompileEnvironment& ce, cr_sex parent, cr_sex leftExpr, cstr leftVarName, CONDITION op, cr_sex rightExpr, const MemberDef& leftDef, const MemberDef& rightDef)
	  {
          UNUSED(leftVarName);
          UNUSED(leftExpr);
          UNUSED(rightExpr);

		  if (leftDef.ResolvedType->InterfaceCount() == 0 || rightDef.ResolvedType->InterfaceCount() == 0)
		  {
			  Throw(parent, "Cannot compare %s to %s", GetFriendlyName(*leftDef.ResolvedType), GetFriendlyName(*rightDef.ResolvedType));
		  }

		  ce.Builder.PushVariable(leftDef);
		  ce.Builder.PushVariable(rightDef);

		  switch (op)
		  {
		  case CONDITION_IF_EQUAL:
			  ce.Builder.Assembler().Append_Invoke(ce.SS.GetScriptCallbacks().idIsSameObject); // Returns boolean in D7
			  break;
		  case CONDITION_IF_NOT_EQUAL:
			  ce.Builder.Assembler().Append_Invoke(ce.SS.GetScriptCallbacks().idIsDifferentObject); // Returns boolean in D7
			  break;
		  default:
			  Throw(parent, "Only == and != supported for interface comparison");
			  break;
		  }
	  }

      bool TryCompileAsCompareToEnum(CCompileEnvironment& ce, cr_sex parent, cr_sex leftExpr, cstr leftVarName, CONDITION op, cr_sex sRightExpr)
      {
          // Either .Friday or Day@Friday
          const IStructure* enumType;
          cstr enumKey;
          if (!TryParseEnumConstant(ce, sRightExpr, OUT enumType, OUT enumKey))
          {
              return false;
          }

          MemberDef leftDef;
          if (!ce.Builder.TryGetVariableByName(leftDef, leftVarName))
          {
              return false;
          }

          auto& type = *leftDef.ResolvedType;

          ValidateEnumConstantType(sRightExpr, enumType, type);

          int64 value = AssignEnumToD4(ce, enumKey, type, sRightExpr);
          UNUSED(value);
          // Now we have (leftVarName op D4)

          ce.Builder.AssignVariableToRegister(leftVarName, VM::REGISTER_D5);
          // Now we have (D5 op D4)

          ce.Builder.Assembler().Append_IntSubtract(VM::REGISTER_D5, GetBitCount(type.VarType()), VM::REGISTER_D4);
          ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D4, VM::REGISTER_D7, GetBitCount(type.VarType()));
          ce.Builder.Assembler().Append_SetIf(op, VM::REGISTER_D7, GetBitCount(type.VarType()));

          return true;
      }

	  bool TryCompileAsCompareStruct(CCompileEnvironment& ce, cr_sex parent, cr_sex leftExpr, cstr leftVarName, CONDITION op, cr_sex rightExpr)
	  {
		  MemberDef leftDef;
		  if (ce.Builder.TryGetVariableByName(leftDef, leftVarName))
		  {
			  cstr rightVarName = rightExpr.c_str();

			  MemberDef rightDef;
			  if (ce.Builder.TryGetVariableByName(rightDef, rightVarName))
			  {
				  if (!leftDef.ResolvedType || !rightDef.ResolvedType) return false;

				  if (leftDef.ResolvedType->VarType() == SexyVarType_Derivative && rightDef.ResolvedType->VarType() == SexyVarType_Derivative)
				  {
					  if (leftDef.ResolvedType->InterfaceCount() != 0 || rightDef.ResolvedType->InterfaceCount() != 0)
					  {
						  CompareObjects(ce, parent, leftExpr, leftVarName, op, rightExpr, leftDef, rightDef);
						  return true;
					  }

					  cstr sop;

					  switch (op)
					  {
					  case CONDITION_IF_EQUAL:
						  sop = "Eq";
						  break;
					  case CONDITION_IF_NOT_EQUAL:
						  sop = "NotEq";
						  break;
					  case CONDITION_IF_GREATER_THAN:
						  sop = "GT";
						  break;
					  case CONDITION_IF_GREATER_OR_EQUAL:
						  sop = "GTE";
						  break;
					  case CONDITION_IF_LESS_THAN:
						  sop = "LT";
						  break;
					  case CONDITION_IF_LESS_OR_EQUAL:
						  sop = "LTE";
						  break;
					  default:
						  Throw(parent, "Operator not supported");
					  }

					  char compareFunction[256];
					  SafeFormat(compareFunction, 256, "Is%s%s%s", sop, leftDef.ResolvedType->Name(), rightDef.ResolvedType->Name());

					  IFunctionBuilder& callee = MustMatchFunction(ce.Builder.Module(), parent, compareFunction);

					  if (callee.NumberOfInputs() != 2 || callee.NumberOfOutputs() != 1)
					  {
						  Throw(parent, "Operator overload function %s must have 2 inputs and 1 output", compareFunction);
					  }

					  if (callee.GetArgumentType(0).VarType() != SexyVarType_Bool)
					  {
						  Throw(parent, "Operator overload function %s must have Bool as output", compareFunction);
					  }

					  if (&callee.GetArgumentType(1) != leftDef.ResolvedType)
					  {
						  Throw(parent, "Operator overload function %s first argument must be of type %s of %s. Not %s of %s", compareFunction,
							  leftDef.ResolvedType->Name(), leftDef.ResolvedType->Module().Name(),
							  callee.GetArgumentType(1).Name(), callee.GetArgumentType(1).Module().Name());
					  }

					  if (&callee.GetArgumentType(2) != rightDef.ResolvedType)
					  {
						  Throw(parent, "Operator overload function %s second argument must be of type %s of %s. Not %s of %s", compareFunction,
							  rightDef.ResolvedType->Name(), rightDef.ResolvedType->Module().Name(),
							  callee.GetArgumentType(2).Name(), callee.GetArgumentType(2).Module().Name());
					  }
					  
					  const int outputStackAllocCount = AllocFunctionOutput(ce, callee, parent);

					  AddArgVariable("input_left", ce, *leftDef.ResolvedType);
					  ce.Builder.PushVariableRef(leftVarName, -1);

					  AddArgVariable("input_right", ce, *rightDef.ResolvedType);
					  ce.Builder.PushVariableRef(rightVarName, -1);

					  AppendFunctionCallAssembly(ce, callee);

					  ce.Builder.MarkExpression(&parent);
					  RepairStack(ce, parent, callee);

					  int outputOffset = GetOutputSFOffset(ce, sizeof(size_t) * 2, outputStackAllocCount);
					  ReturnOutput(ce, outputOffset, SexyVarType_Bool);

					  return true;
				  }
			  }
		  }

		  return false;
	  }

      void CompileBinaryCompareVariableVsCompound(CCompileEnvironment& ce, cr_sex parent, CONDITION op)
      {
          ICodeBuilder& builder = ce.Builder;

          cr_sex leftExpr = parent[0];
          cr_sex rightExpr = parent[2];

          if (IsAtomic(leftExpr) && TryCompileAsCompareStruct(ce, parent, leftExpr, leftExpr.c_str(), op, rightExpr)) return;

          SexyVarType varLType = GetAtomicValueAnyNumeric(ce, leftExpr, leftExpr.c_str(), VM::REGISTER_D8);
          if (!TryCompileArithmeticExpression(ce, rightExpr, true, varLType))
          {
              Throw(rightExpr, "Failed to compile expression as a numeric value");
          }

          ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D7 + 2, GetBitCount(varLType));

          AddBinaryComparison(parent, builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, varLType);
      }

      void CompileBinaryCompareVariableVsVariable(CCompileEnvironment& ce, cr_sex parent, cr_sex leftExpr, cstr leftVarName, CONDITION op, cr_sex rightExpr)
      {
         ICodeBuilder& builder = ce.Builder;

		 if (TryCompileAsCompareStruct(ce, parent, leftExpr, leftVarName, op, rightExpr)) return;
         if (TryCompileAsCompareToEnum(ce, parent, leftExpr, leftVarName, op, rightExpr)) return;

         SexyVarType varLType = GetAtomicValueAnyNumeric(ce, leftExpr, leftVarName, VM::REGISTER_D8);
         SexyVarType varRType = GetAtomicValueAnyNumeric(ce, rightExpr, rightExpr.c_str(), VM::REGISTER_D9);

         if (varLType != varRType)
         {
            Throw(parent, ("Cannot compare left with right, they are of different types"));
         }

         AddBinaryComparison(parent, builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, varLType);
      }

      void CompileBinaryBooleanVariableVsVariable(CCompileEnvironment& ce, cr_sex parent, cr_sex sLeftVarName, LOGICAL_OP op, cr_sex sRightVarName)
      {
         SexyVarType varLType = ce.Builder.GetVarType(sLeftVarName.c_str());
         SexyVarType varRType = ce.Builder.GetVarType(sRightVarName.c_str());

         if (varLType == SexyVarType_Bad)
         {
             if (!TryCompileArithmeticExpression(ce, sLeftVarName, false, SexyVarType_Bool))
             {
                 Throw(sLeftVarName, "The LHS is neither a literal, identifier, nor recognized as a boolean valued expression");
             }

             // assembly placed the LHS boolean value in D7

             if (varLType == SexyVarType_Bool)
             {
                 ce.Builder.AssignVariableToRegister(sRightVarName.c_str(), VM::REGISTER_D8);
                 AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D7, op);
                 return;
             }
             else
             {
                 ce.Builder.Assembler().Append_PushRegister(VM::REGISTER_D7, BITCOUNT_32);
                 if (!TryCompileArithmeticExpression(ce, sRightVarName, false, SexyVarType_Bool))
                 {
                     Throw(sRightVarName, "The LHS is neither a literal, identifier, nor recognized as a boolean valued expression");
                 }

                 // assembly placed the RHS boolean value in D7
                 ce.Builder.Assembler().Append_RestoreRegister(VM::REGISTER_D8, BITCOUNT_32);
                 AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D7, op);
                 return;
             }
         }
         else if (varLType == SexyVarType_Derivative)
         {
            Throw(parent, "The LHS is a derived type, and cannot be used in boolean comparisons");
         }
         else if (varLType != SexyVarType_Bool)
         {
            Throw(parent, "The LHS is not a boolean type");
         }

         if (varRType == SexyVarType_Bad)
         {
             if (!TryCompileArithmeticExpression(ce, sRightVarName, false, SexyVarType_Bool))
             {
                 Throw(sRightVarName, "The RHS is neither a literal, identifier, nor recognized as a boolean valued expression");
             }

             // assembly placed the boolean value in D7
             ce.Builder.AssignVariableToRegister(sLeftVarName.c_str(), VM::REGISTER_D8);
             AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D7, op);
             return;
         }
         else if (varRType == SexyVarType_Derivative)
         {
            Throw(parent, "The RHS is a derived type, and cannot be used in boolean comparisons");
         }
         else if (varRType != SexyVarType_Bool)
         {
            Throw(parent, "The RHS is not a boolean type");
         }

         ce.Builder.AssignVariableToRegister(sLeftVarName.c_str(), VM::REGISTER_D8);
         ce.Builder.AssignVariableToRegister(sRightVarName.c_str(), VM::REGISTER_D9);
         AddBinaryBoolean(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op);
      }

      void CompileBinaryCompareAtomicVsCompound(CCompileEnvironment& ce, cr_sex parent, cstr varName, CONDITION op, cr_sex s, bool leftToRight)
      {
         int A = leftToRight ? 1 : 2;
         int B = leftToRight ? 2 : 1;
         cstr helper = leftToRight ? "LHS" : "RHS";

         SexyVarType type = ce.Builder.GetVarType(varName);
         if (type == SexyVarType_Derivative)
         {
            Throw(parent, "%s was of derived type and cannot be directly used in a comparison expression", helper);
         }
         else if (type == SexyVarType_Bad)
         {
            type = Parse::GetLiteralType(varName);
            if (!IsPrimitiveType(type) && leftToRight)
            {
                CompileBinaryCompareVariableVsCompound(ce, parent, op);
                return;
            }

            VariantValue value;
            if (Parse::TryParse(OUT value, type, varName) != Parse::PARSERESULT_GOOD)
            {
               Throw(parent, "%s was not parsed either as a literal, or as an identifier", helper);
            }

            ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + A, value, GetBitCount(type));
         }
         else
         {
            ce.Builder.AssignVariableToRegister(varName, VM::REGISTER_D7 + A);
         }

		 AddArchiveRegister(ce, VM::REGISTER_D7 + A, VM::REGISTER_D7 + A, GetBitCount(type));

		 // An enum variable compared with an enum expression, e.g. (a == (Access@Read | .Write)), takes the expression's enum type from the variable
		 MemberDef def;
		 if (!ce.Builder.TryGetVariableByName(OUT def, varName) || !TryCompileEnumArithmeticExpression(ce, s, *def.ResolvedType))
		 {
			 TryCompileArithmeticExpression(ce, s, true, type);
		 }
		 ce.Builder.PopLastVariables(1,true);

         ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D7 + B, GetBitCount(type));

         AddBinaryComparison(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, type);
      }

      // Compile code to evaluate a boolean and leave the value in D7
      void CompileBinaryCompareExpression(CCompileEnvironment& ce, cr_sex parent, cr_sex left, CONDITION op, cr_sex right)
      {
         // Types: literal, variable, compound expression
         if (IsAtomic(left))
         {
            cstr leftString = left.c_str();
            SexyVarType lType = Parse::GetLiteralType(leftString);
            if (IsPrimitiveType(lType))
            {
               if (IsAtomic(right))
               {
                  cstr rightString = right.c_str();
                  SexyVarType rType = Parse::GetLiteralType(rightString);

                  if (IsPrimitiveType(rType))
                  {
                     CompileBinaryCompareLiteralVsLiteral(ce, parent, leftString, lType, op, rightString, rType);
                  }
                  else
                  {
                     CompileBinaryCompareLiteralVsVariable(ce, parent, leftString, lType, op, rightString);
                  }
               }
               else
               {
                  CompileBinaryCompareAtomicVsCompound(ce, parent, left.c_str(), op, right, false);
               }
            }
            else
            {
               if (IsAtomic(right))
               {
                  cstr rightString = right.c_str();
                  SexyVarType rType = Parse::GetLiteralType(rightString);

                  if (IsPrimitiveType(rType))
                  {
                     CompileBinaryCompareVariableVsLiteral(ce, parent, leftString, op, rightString, rType, left);
                  }
                  else
                  {
                     CompileBinaryCompareVariableVsVariable(ce, parent, left, leftString, op, right);
                  }
               }
               else if (!IsCompound(right))
               {
                  Throw(parent, ("RHS neither atomic nor compound"));
               }
               else
               {
                  CompileBinaryCompareAtomicVsCompound(ce, parent, left.c_str(), op, right, true);
               }
            }
         }
         else
         {
            if (IsAtomic(right))
            {
               CompileBinaryCompareAtomicVsCompound(ce, parent, right.c_str(), op, left, false);
            }
            else if (!IsCompound(right))
            {
               Throw(parent, ("RHS is neither atomic nor compound"));
            }
            else
            {
               SexyVarType guessType = GuessType(parent, ce.Builder);
               if (IsPrimitiveType(guessType))
               {
                  BITCOUNT bits = GetBitCount(guessType);

                  TryCompileArithmeticExpression(ce, left, true, guessType);

                  AddArchiveRegister(ce, VM::REGISTER_D7, VM::REGISTER_D8, bits);
                  TryCompileArithmeticExpression(ce, right, true, guessType);
                  ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D7 + 2, GetBitCount(guessType));
                  ce.Builder.PopLastVariables(1,true);

                  AddBinaryComparison(parent, ce.Builder.Assembler(), VM::REGISTER_D7, VM::REGISTER_D8, VM::REGISTER_D9, op, guessType);
               }
               else
               {
                  Throw(parent, ("Cannot infer types in the comparison"));
               }
            }
         }
      }

      void CompileBinaryBooleanLiteralVsCompoundExpression(CCompileEnvironment& ce, cr_sex parent, int32 value, LOGICAL_OP op, cr_sex right)
      {
         bool invert = false;

         if (value == 0)
         {
            switch (op)
            {
            case LOGICAL_OP_AND:
               // (0 AND (x)) => (0)
               ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, Variants::ValueFalse(), BITCOUNT_32);
               return;
            case LOGICAL_OP_XOR:
            case LOGICAL_OP_OR:
               // (0 OR (x)) => (0 XOR (x)) => (x)
               break;
            }
         }
         else
         {
            switch (op)
            {
            case LOGICAL_OP_AND:
               // (1 AND (x)) => (x)
               break;
            case LOGICAL_OP_OR:
               // (1 OR (x) => (1)
               ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, Variants::ValueTrue(), BITCOUNT_32);
               return;
            case LOGICAL_OP_XOR:
               // (1 XOR (x)) => (NOT (x))
               invert = true;
               break;
            }
         }

         int offset = invert ? 2 : 0;

         int nElements = right.NumberOfElements();
         if (nElements == 3)
         {
            bool negate = false;
            if (!TryCompileBooleanExpression(ce, right, true, negate))
            {
               Throw(parent, ("Expecting a boolean valued expression on the RHS"));
            }

            if (invert)
            {
               ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D7 + offset, BITCOUNT_32);
            }

            if (negate) ce.Builder.Assembler().Append_BooleanNot(VM::REGISTER_D7);

            if (invert)
            {
               // (1 - truth_value) toggles the truth_value
               ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7 + 1, Variants::FromValue(1), BITCOUNT_32);
               ce.Builder.Assembler().Append_IntSubtract(VM::REGISTER_D7 + 1, BITCOUNT_32, VM::REGISTER_D7 + offset);
            }
         }
         else
         {
            Throw(parent, ("Expecting a boolean valued expression on the RHS"));
         }
      }

      void AppendBooleanLogicalOp(cr_sex src, LOGICAL_OP op, VM::IAssembler& assember, int registerA, int registerB)
      {
         switch (op)
         {
         case LOGICAL_OP_AND:
            assember.Append_LogicalAND(registerA, BITCOUNT_32, registerB);
            break;
         case LOGICAL_OP_OR:
            assember.Append_LogicalOR(registerA, BITCOUNT_32, registerB);
            break;
         case LOGICAL_OP_XOR:
            assember.Append_LogicalXOR(registerA, BITCOUNT_32, registerB);
            break;
         default:
            Throw(src, ("Unhandled logical op type"));
         }
      }

      void CompileBinaryBooleanVariableVsCompoundExpression(CCompileEnvironment& ce, cr_sex parent, cstr leftString, LOGICAL_OP op, cr_sex right)
      {
         SexyVarType type = ce.Builder.GetVarType(leftString);
         if (type != SexyVarType_Bool)
         {
            Throw(parent, ("Expecting boolean variable on LHS"));
         }

         bool negate = false;
         if (TryCompileBooleanExpression(ce, right, true, negate))
         {
            if (negate) ce.Builder.Assembler().Append_BooleanNot(VM::REGISTER_D7);
            ce.Builder.AssignVariableToRegister(leftString, VM::REGISTER_D8);
            ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D9, GetBitCount(type));
            AppendBooleanLogicalOp(parent, op, ce.Builder.Assembler(), VM::REGISTER_D8, VM::REGISTER_D9);
            return;
         }
         else
         {
            Throw(parent, ("Cannot interpret RHS as a binary predicate expression"));
         }
      }

      void CompileBinaryBooleanCompoundVsCompound(CCompileEnvironment& ce, cr_sex parent, cr_sex left, LOGICAL_OP op, cr_sex right)
      {
         bool negate = false;
         if (!TryCompileBooleanExpression(ce, left, true, negate))
         {
            Throw(left, ("Cannot compile LHS as boolean binary predicate"));
         }

         if (negate) ce.Builder.Assembler().Append_BooleanNot(VM::REGISTER_D7);

         AddArchiveRegister(ce, VM::REGISTER_D7, VM::REGISTER_D8, BITCOUNT_32);
         negate = false;
         if (!TryCompileBooleanExpression(ce, right, true, negate))
         {
            Throw(left, ("Cannot compile RHS as boolean binary predicate"));
         }

         if (negate) ce.Builder.Assembler().Append_BooleanNot(VM::REGISTER_D7);
         ce.Builder.PopLastVariables(1,true);

         ce.Builder.Assembler().Append_MoveRegister(VM::REGISTER_D7, VM::REGISTER_D7 + 2, BITCOUNT_32);

         AppendBooleanLogicalOp(parent, op, ce.Builder.Assembler(), VM::REGISTER_D8, VM::REGISTER_D9);
      }

      void CompileBinaryBooleanAtomicVsCompoundExpression(CCompileEnvironment& ce, cr_sex parent, cstr leftString, LOGICAL_OP op, cr_sex right)
      {
         SexyVarType lType = ce.Builder.GetVarType(leftString);
         if (lType == SexyVarType_Derivative)
         {
            Throw(parent, "%s was of a derived type, and cannot be directly used in boolean expressions", leftString);
         }
         else if (lType == SexyVarType_Bad)
         {
            int32 value;
            if (Parse::TryParseBoolean(OUT value, leftString) != Parse::PARSERESULT_GOOD)
            {
               Throw(parent, "In the boolean expression %s was neither an identifier nor a known boolean value", leftString);
            }

            CompileBinaryBooleanLiteralVsCompoundExpression(ce, parent, value, op, right);
            return;
         }
         else if (lType != SexyVarType_Bool)
         {
            Throw(parent, "Identifier %s in the LHS of the boolean expression was not of underlying type Int32", leftString);
         }

         CompileBinaryBooleanVariableVsCompoundExpression(ce, parent, leftString, op, right);
      }

      // Compile code to evaluate a boolean and leave the value in D7
      void CompileBinaryBooleanExpression(CCompileEnvironment& ce, cr_sex parent, cr_sex left, LOGICAL_OP op, cr_sex right)
      {
         // Types: literal, variable, compound expression
         if (IsAtomic(left))
         {
            cstr leftString = left.c_str();

            if (IsCompound(right))
            {
               CompileBinaryBooleanAtomicVsCompoundExpression(ce, parent, leftString, op, right);
               return;
            }
            if (!IsAtomic(right))
            {
               Throw(parent, "The RHS in the boolean expression is neither an atomic nor compound expression");
            }

            cstr rightString = right.c_str();

            int32 lValue;
            if (Parse::TryParseBoolean(OUT lValue, leftString) == Parse::PARSERESULT_GOOD)
            {
               int32 rValue;
               if (Parse::TryParseBoolean(OUT rValue, rightString) == Parse::PARSERESULT_GOOD)
               {
                  CompileBinaryBooleanLiteralVsLiteral(ce, parent, lValue, op, rValue);
               }
               else
               {
                  CompileBinaryBooleanLiteralVsVariable(ce, parent, lValue, op, right);
               }
            }
            else
            {
               int32 rValue;
               if (Parse::TryParseBoolean(OUT rValue, IN rightString) == Parse::PARSERESULT_GOOD)
               {
                  CompileBinaryBooleanLiteralVsVariable(ce, parent, rValue, op, left);
               }
               else
               {
                  CompileBinaryBooleanVariableVsVariable(ce, parent, left, op, right);
               }
            }

            return;
         }
         else if (!IsCompound(left))
         {
            Throw(parent, ("LHS neither atomic nor compound type"));
         }

         if (IsAtomic(right))
         {
            CompileBinaryBooleanAtomicVsCompoundExpression(ce, parent, right.c_str(), op, left);
         }
         else
         {
            CompileBinaryBooleanCompoundVsCompound(ce, parent, left, op, right);
         }
      }

      const IFunction* TryGetMethod(const MemberDef& def, cstr methodName)
      {
         if (IsCapital(methodName[0]))
         {
            TokenBuffer localMethodName;
            StringPrint(localMethodName, ("%s.%s"), def.ResolvedType->Name(), methodName);
            return def.ResolvedType->Module().FindFunction(localMethodName);
         }
         else
         {
            return NULL;
         }
      }

      bool TryCompileBooleanValuedFunction(CCompileEnvironment& ce, cr_sex src, bool expected)
      {
          UNUSED(expected);
          return TryCompileFunctionCallAndReturnValue(ce, src, SexyVarType_Bool, NULL, NULL);
      }

      CONDITION GetBinaryComparisonOp(cr_sex opExpr, bool negate)
      {
         sexstring op = opExpr.String();
         if (AreEqual(op, ">")) return negate ? CONDITION_IF_LESS_OR_EQUAL : CONDITION_IF_GREATER_THAN;
         if (AreEqual(op, "<"))	return negate ? CONDITION_IF_GREATER_OR_EQUAL : CONDITION_IF_LESS_THAN;
         if (AreEqual(op, ">=")) return negate ? CONDITION_IF_LESS_THAN : CONDITION_IF_GREATER_OR_EQUAL;
         if (AreEqual(op, "<=")) return negate ? CONDITION_IF_GREATER_THAN : CONDITION_IF_LESS_OR_EQUAL;
         if (AreEqual(op, "!=")) return negate ? CONDITION_IF_EQUAL : CONDITION_IF_NOT_EQUAL;
         if (AreEqual(op, "==")) return negate ? CONDITION_IF_NOT_EQUAL : CONDITION_IF_EQUAL;

         Throw(opExpr, "Cannot interpret as a comparison operator");
      }

      LOGICAL_OP GetBinaryLogicalOp(cr_sex opExpr)
      {
         sexstring op = opExpr.String();
         if (AreEqual(op, "and")) return LOGICAL_OP_AND;
         if (AreEqual(op, "or"))	return LOGICAL_OP_OR;
         if (AreEqual(op, "xor")) return LOGICAL_OP_XOR;

         Throw(opExpr, "Cannot interpret as a binary logical operation");
      }

      // Flag test, e.g. (access & .Read) or (access & Access@Read), which is true if (access & key) != 0, so a key with several bits tests if any of them is set.
      // The lhs is a variable or member of the enum type E. With a qualified key, E@Key, it may instead be a plain integer of E's underlying type.
      // Leaves the Bool result in D7
      void CompileEnumFlagTest(CCompileEnvironment& ce, cr_sex s, cr_sex left, cr_sex right, CONDITION op)
      {
          if (!IsEnumConstantSyntax(right))
          {
              Throw(right, "Expecting an enum key on the right of &, e.g. (v & .Key) or (v & EnumType@Key)");
          }

          cstr leftName = left.c_str();

          MemberDef leftDef;
          if (!IsAtomic(left) || !ce.Builder.TryGetVariableByName(OUT leftDef, leftName))
          {
              Throw(left, "Expecting a variable on the left of &, e.g. (v & .Key) or (v & EnumType@Key)");
          }

          const IStructure& leftType = *leftDef.ResolvedType;

          const IStructure* keyType;
          cstr key;
          TryParseEnumConstant(ce, right, OUT keyType, OUT key);

          if (keyType == nullptr)
          {
              // .Key takes its type from the lhs
              if (leftType.IsEnumType())
              {
                  keyType = &leftType;
              }
              else if (leftType.IsStrongType())
              {
                  Throw(right, "%s is of type %s, which has no enum values", leftName, GetFriendlyName(leftType));
              }
              else
              {
                  Throw(right, "Cannot infer the enum type of %s from %s %s. Qualify it, e.g. <EnumType>@%s", right.c_str(), GetFriendlyName(leftType), leftName, key);
              }
          }
          else if (&leftType != keyType)
          {
              if (leftType.IsStrongType())
              {
                  Throw(right, "Type mismatch: %s is of type %s, but %s is of type %s", right.c_str(), GetFriendlyName(*keyType), leftName, GetFriendlyName(leftType));
              }

              if (leftType.VarType() != keyType->VarType())
              {
                  Throw(right, "%s is %s, but %s is of type %s, which is based on %s", leftName, GetFriendlyName(leftType), right.c_str(), GetFriendlyName(*keyType), GetTypeName(keyType->VarType()));
              }
          }

          SexyVarType type = keyType->VarType();
          if (type != SexyVarType_Int32 && type != SexyVarType_Int64)
          {
              Throw(right, "& requires an integer enum type, but %s is based on %s", GetFriendlyName(*keyType), GetTypeName(type));
          }

          BITCOUNT bits = GetBitCount(type);

          TryCompileEnumLiteralToRegister(ce, right, *keyType, VM::REGISTER_D9);
          ce.Builder.AssignVariableToRegister(leftName, VM::REGISTER_D8);
          ce.Builder.Assembler().Append_LogicalAND(VM::REGISTER_D8, bits, VM::REGISTER_D9); // D7 = D8 & D9
          ce.Builder.Assembler().Append_SetIf(op, VM::REGISTER_D7, bits);
      }

      bool TryCompileBooleanExpression(CCompileEnvironment& ce, cr_sex s, bool expected, bool& negate)
      {
          if (IsCompound(s))
          {
              cr_sex s0 = s[0];
              if (s.NumberOfElements() == 1)
              {
                  cr_sex onlyChild = s0;
                  return TryCompileBooleanExpression(ce, onlyChild, expected, negate);
              }
              if (s.NumberOfElements() == 2)
              {
                  if (TryCompileBooleanValuedFunction(ce, s, expected))
                  {
                      return true;
                  }

                  cr_sex notIndicator = s0;
                  AssertAtomic(notIndicator);
                  if (AreEqual(notIndicator.String(), "not"))
                  {
                      cr_sex onlyChild = s.GetElement(1);
                      negate = !negate;
                      return TryCompileBooleanExpression(ce, onlyChild, expected, negate);
                  }
                  else
                  {
                      if (expected)
                      {
                          Throw(s, "Expected 'not' symbol in first argument of a two element binary expression");
                      }
                      return false;
                  }
              }
              if (s.NumberOfElements() == 3)
              {
                  cr_sex left = s0;
                  cr_sex opExpr = s.GetElement(1);
                  cr_sex right = s.GetElement(2);

                  if (IsBinaryCompareOperator(opExpr))
                  {
                      CONDITION op = GetBinaryComparisonOp(opExpr, negate);
                      // Add code to evaluate an expression and copy the result to the tempIndex
                      CompileBinaryCompareExpression(ce, s, left, op, right);

                      negate = false;
                      return true;
                  }
                  else if (IsBinaryBooleanOperator(opExpr))
                  {
                      LOGICAL_OP op = GetBinaryLogicalOp(opExpr);
                      CompileBinaryBooleanExpression(ce, s, left, op, right);
                      return true;
                  }
                  else if (IsAtomic(opExpr) && AreEqual(opExpr.String(), "&"))
                  {
                      // Flag test, (v & .Key)
                      CompileEnumFlagTest(ce, s, left, right, negate ? CONDITION_IF_EQUAL : CONDITION_IF_NOT_EQUAL);
                      negate = false;
                      return true;
                  }
                  else
                  {
                      if (TryCompileBooleanValuedFunction(ce, s, expected))
                      {
                          return true;
                      }

                      if (expected)
                      {
                          Throw(s, "Expected boolean expression, but could not see a binary predicate operator");
                      }
                      // No binary predicate operator
                      return false;
                  }
              }
              else
              {
                  if (TryCompileBooleanValuedFunction(ce, s, expected))
                  {
                      return true;
                  }

                  if (expected)
                  {
                      Throw(s, "Expected expression with 3 elements. This expression had %d elements", s.NumberOfElements());
                  }
                  // All binary predicate expressions have 3 elements
                  return false;
              }
          }
          else if (IsAtomic(s))
          {
              cstr token = s.c_str();

              VariantValue value;
              if (Parse::TryParseBoolean(OUT value.int32Value, IN token) == Parse::PARSERESULT_GOOD)
              {
                  if (negate) value.int32Value = !value.int32Value;
                  ce.Builder.Assembler().Append_SetRegisterImmediate(VM::REGISTER_D7, value, BITCOUNT_32);
                  return true;
              }
              else
              {
                  auto varType = ce.Builder.GetVarType(token);
                  if (SexyVarType_Bool == varType)
                  {
                      ce.Builder.AssignVariableToRegister(token, VM::REGISTER_D7);
                      return true;
                  }
                  else if (varType == SexyVarType_Derivative)
                  {
                      MemberDef def;
                      if (!ce.Builder.TryGetVariableByName(def, token))
                      {
                          if (expected) Throw(s, "Cannot interpret '%s' as a variable. Not implemented", token);
                          else return false;
                      }

                      if (Eq(def.ResolvedType->Name(), "_MapNode"))
                      {
                          // Node ref to D7
                          AddSymbol(ce.Builder, "%s", token);
                          ce.Builder.AssignVariableToRegister(token, VM::REGISTER_D7);
                          AppendInvoke(ce, GetMapCallbacks(ce).DoesMapNodeExist, s);
                          return true;
                      }

                      if (expected) Throw(s, "(%s %s) -> Bool. Not implemented", GetFriendlyName(*def.ResolvedType), token);
                      else return false;
                  }
                  else
                  {
                      if (TryCompileBooleanValuedFunction(ce, s, expected))
                      {
                          return true;
                      }

                      if (expected)
                      {
                          Throw(s, ("Expected binary expression, but found an identifier/literal not of the boolean type"));
                      }
                      // not a boolean
                      return false;
                  }
              }
          }
          else
          {
              if (expected)
              {
                  Throw(s, ("Expected binary expression, but expression was neither atomic nor compound"));
              }
              // not an atomic or a compound
              return false;
          }
      }
   } // Script
}//Sexy