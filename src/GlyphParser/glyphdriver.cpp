/*
 * Copyright (c) 2015-2020 DigitalKhatt contributors
 * SPDX-License-Identifier: MIT
 * See LICENSE in the repository root for the full license text.
 */

#include <fstream>
#include <sstream>

#include "glyphdriver.h"
#include "glyphscanner.h"

namespace glyphparser {

	Driver::Driver(class Glyph& _glyph)
		: trace_scanning(false),
		trace_parsing(false),
		glyph(_glyph)
	{
	}

	bool Driver::parse_stream(std::istream& in, const std::string& sname)
	{
		streamname = sname;
		diagnostic.clear();
		glyphCount = 0;

		Scanner scanner(*this ,&in);
		scanner.set_debug(trace_scanning);
		this->lexer = &scanner;

		Parser parser(*this, &glyph);
		parser.set_debug_level(trace_parsing);
		return parser.parse() == 0 && diagnostic.empty();
	}

	bool Driver::parse_file(const std::string &filename)
	{
		std::ifstream in(filename.c_str());
		if (!in.good()) return false;
		return parse_stream(in, filename);
	}

	bool Driver::parse_string(const std::string &input, const std::string& sname)
	{
		std::istringstream iss(input);
		return parse_stream(iss, sname);
	}

	void Driver::error(const class location& l,
		const std::string& m)
	{
		if (streamname.empty())
			streamname = glyph.name().isEmpty() ? "glyph source" : glyph.name().toStdString();
		if (diagnostic.empty()) {
			diagnostic = m;
			errorLine = l.begin.line;
			errorColumn = l.begin.column;
		}
		std::cerr << l << ": " << m << std::endl;
	}

	void Driver::error(const std::string& m)
	{
		if (diagnostic.empty()) diagnostic = m;
		std::cerr << m << std::endl;
	}

}
