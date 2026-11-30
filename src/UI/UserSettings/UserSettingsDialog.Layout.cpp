// Evaluates the $token$ layout expressions used by X, Y, W and H.

#include <Phobos.h>

#include <CCFileClass.h>
#include <CCINIClass.h>
#include <GameOptionsClass.h>
#include <SessionClass.h>
#include <ThemeClass.h>
#include <Unsorted.h>

#include <Utilities/GeneralUtils.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>

#include <CommCtrl.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "UserSettingsDialog.Internal.h"

namespace UserSettingsDialog
{

	namespace Detail
	{
		// Minimal integer expression parser used by the dynamic layout syntax.
		// Supports + - * /, parentheses and unary signs. No function calls and no
		// variable lookups happen here; $tokens$ are substituted beforehand.
		struct ExpressionParser
		{
			const char* Cursor = nullptr;
			bool Ok = true;

			static int Clamp(long long value)
			{
				if (value < INT_MIN)
					return INT_MIN;

				if (value > INT_MAX)
					return INT_MAX;

				return static_cast<int>(value);
			}

			void SkipSpaces()
			{
				while (*Cursor == ' ' || *Cursor == '\t')
					++Cursor;
			}

			int ParseFactor()
			{
				SkipSpaces();

				if (*Cursor == '+')
				{
					++Cursor;
					return ParseFactor();
				}

				if (*Cursor == '-')
				{
					++Cursor;
					return -ParseFactor();
				}

				if (*Cursor == '(')
				{
					++Cursor;
					const int value = ParseExpression();
					SkipSpaces();

					if (*Cursor == ')')
						++Cursor;
					else
						Ok = false;

					return value;
				}

				if (*Cursor < '0' || *Cursor > '9')
				{
					Ok = false;
					return 0;
				}

				long long value = 0;

				while (*Cursor >= '0' && *Cursor <= '9')
				{
					const int digit = *Cursor - '0';

					if (value > (INT_MAX - digit) / 10)
						value = INT_MAX;
					else
						value = value * 10 + digit;

					++Cursor;
				}

				return Clamp(value);
			}

			int ParseTerm()
			{
				int value = ParseFactor();
				SkipSpaces();

				while (Ok && (*Cursor == '*' || *Cursor == '/'))
				{
					const char op = *Cursor++;
					const int right = ParseFactor();
					SkipSpaces();

					if (op == '*')
						value = Clamp(static_cast<long long>(value) * right);
					else if (right != 0)
						value /= right;
					else
						Ok = false;
				}

				return value;
			}

			int ParseExpression()
			{
				int value = ParseTerm();
				SkipSpaces();

				while (Ok && (*Cursor == '+' || *Cursor == '-'))
				{
					const char op = *Cursor++;
					const int right = ParseTerm();
					value = Clamp(op == '+'
						? static_cast<long long>(value) + right
						: static_cast<long long>(value) - right);
					SkipSpaces();
				}

				return value;
			}
		};

		std::string TrimToken(const std::string& text)
		{
			const size_t first = text.find_first_not_of(" \t");

			if (first == std::string::npos)
				return std::string();

			const size_t last = text.find_last_not_of(" \t");
			return text.substr(first, last - first + 1);
		}

		// Resolves one $token$. Supported tokens:
		//   $DlgW$ / $DlgH$ (also Width/Height)
		//   $Name.X$ $Name.Y$ $Name.W$ $Name.H$ $Name.Right$ $Name.Bottom$
		bool ResolveLayoutToken(const std::string& rawToken, int& value)
		{
			const std::string token = TrimToken(rawToken);

			if (!_stricmp(token.c_str(), "DlgW") || !_stricmp(token.c_str(), "Width")
				|| !_stricmp(token.c_str(), "DlgWidth"))
			{
				value = PageDlgW;
				return true;
			}

			if (!_stricmp(token.c_str(), "DlgH") || !_stricmp(token.c_str(), "Height")
				|| !_stricmp(token.c_str(), "DlgHeight"))
			{
				value = PageDlgH;
				return true;
			}

			const size_t dot = token.find('.');

			if (dot == std::string::npos)
				return false;

			const std::string name = TrimToken(token.substr(0, dot));
			const std::string field = TrimToken(token.substr(dot + 1));

			for (const Control& control : Controls)
			{
				if (_stricmp(name.c_str(), control.Name.c_str()))
					continue;

				if (!_stricmp(field.c_str(), "X"))
					value = control.X;
				else if (!_stricmp(field.c_str(), "Y"))
					value = control.Y;
				else if (!_stricmp(field.c_str(), "W") || !_stricmp(field.c_str(), "Width"))
					value = control.W;
				else if (!_stricmp(field.c_str(), "H") || !_stricmp(field.c_str(), "Height"))
					value = control.H;
				else if (!_stricmp(field.c_str(), "Right"))
					value = control.X + control.W;
				else if (!_stricmp(field.c_str(), "Bottom"))
					value = control.Y + control.H;
				else
					return false;

				return true;
			}

			return false;
		}

		bool EvaluateLayout(const std::string& text, int& value)
		{
			std::string expanded;
			expanded.reserve(text.size() + 16);

			for (size_t i = 0; i < text.size();)
			{
				if (text[i] != '$')
				{
					expanded.push_back(text[i++]);
					continue;
				}

				const size_t end = text.find('$', i + 1);

				if (end == std::string::npos)
				{
					expanded.append(text.substr(i));
					break;
				}

				int tokenValue = 0;

				if (!ResolveLayoutToken(text.substr(i + 1, end - i - 1), tokenValue))
					return false;

				char buffer[16] = {};
				_itoa_s(tokenValue, buffer, 10);
				expanded.append(buffer);
				i = end + 1;
			}

			ExpressionParser parser;
			parser.Cursor = expanded.c_str();
			value = parser.ParseExpression();
			parser.SkipSpaces();
			return parser.Ok && *parser.Cursor == '\0';
		}

		void ResolveLayout(Control& control)
		{
			int value = 0;

			if (control.XText.find('$') != std::string::npos && EvaluateLayout(control.XText, value))
				control.X = value;

			if (control.YText.find('$') != std::string::npos && EvaluateLayout(control.YText, value))
				control.Y = value;

			if (control.WText.find('$') != std::string::npos && EvaluateLayout(control.WText, value))
				control.W = std::max(1, value);

			if (control.HText.find('$') != std::string::npos && EvaluateLayout(control.HText, value))
				control.H = std::max(1, value);
		}

		int ControlOriginX(const Control& control)
		{
			if (control.ParentIndex >= 0 && control.ParentIndex < static_cast<int>(Controls.size()))
				return Controls[control.ParentIndex].X;

			return 0;
		}

		int ControlOriginY(const Control& control)
		{
			if (control.ParentIndex >= 0 && control.ParentIndex < static_cast<int>(Controls.size()))
				return Controls[control.ParentIndex].Y;

			return 0;
		}
	}
}
