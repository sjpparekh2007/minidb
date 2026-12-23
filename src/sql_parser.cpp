#include "sql_parser.hpp"
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace minidb {

std::string SqlParser::cond_op_to_string(CondOp op) {
    switch (op) {
        case CondOp::EQ:      return "=";
        case CondOp::NEQ:     return "!=";
        case CondOp::LT:      return "<";
        case CondOp::LTE:     return "<=";
        case CondOp::GT:      return ">";
        case CondOp::GTE:     return ">=";
        case CondOp::BETWEEN: return "BETWEEN";
        case CondOp::LIKE:    return "LIKE";
    }
    return "?";
}

bool SqlParser::tokenize(const std::string& sql, std::vector<Token>& out, std::string& err) {
    out.clear();
    size_t i = 0;
    size_t n = sql.size();

    while (i < n) {
        char c = sql[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        // Single-line comment --
        if (c == '-' && i + 1 < n && sql[i + 1] == '-') {
            while (i < n && sql[i] != '\n') ++i;
            continue;
        }
        // Single-char punctuation
        if (c == '*') { out.push_back(Token(TokenType::STAR, "*", i)); ++i; continue; }
        if (c == ',') { out.push_back(Token(TokenType::COMMA, ",", i)); ++i; continue; }
        if (c == ';') { out.push_back(Token(TokenType::SEMICOLON, ";", i)); ++i; continue; }
        if (c == '(') { out.push_back(Token(TokenType::LPAREN, "(", i)); ++i; continue; }
        if (c == ')') { out.push_back(Token(TokenType::RPAREN, ")", i)); ++i; continue; }
        if (c == '=') { out.push_back(Token(TokenType::EQ, "=", i)); ++i; continue; }

        if (c == '!' && i + 1 < n && sql[i + 1] == '=') {
            out.push_back(Token(TokenType::NEQ, "!=", i));
            i += 2;
            continue;
        }
        if (c == '<') {
            if (i + 1 < n && sql[i + 1] == '=') { out.push_back(Token(TokenType::LTE, "<=", i)); i += 2; }
            else if (i + 1 < n && sql[i + 1] == '>') { out.push_back(Token(TokenType::NEQ, "<>", i)); i += 2; }
            else { out.push_back(Token(TokenType::LT, "<", i)); ++i; }
            continue;
        }
        if (c == '>') {
            if (i + 1 < n && sql[i + 1] == '=') { out.push_back(Token(TokenType::GTE, ">=", i)); i += 2; }
            else { out.push_back(Token(TokenType::GT, ">", i)); ++i; }
            continue;
        }

        // String literal '...' (supports escaped '' )
        if (c == '\'' || c == '\"') {
            char quote = c;
            size_t start = i++;
            std::string val;
            bool closed = false;
            while (i < n) {
                if (sql[i] == quote) {
                    if (i + 1 < n && sql[i + 1] == quote) {
                        val.push_back(quote);
                        i += 2;
                    } else {
                        ++i;
                        closed = true;
                        break;
                    }
                } else {
                    val.push_back(sql[i++]);
                }
            }
            if (!closed) {
                std::ostringstream oss;
                oss << "Unterminated string literal at position " << start << ".";
                err = oss.str();
                return false;
            }
            out.push_back(Token(TokenType::STRING_LIT, val, start));
            continue;
        }

        // Number literal (supports optional leading '-')
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '-' && i + 1 < n && std::isdigit(static_cast<unsigned char>(sql[i + 1])))) {
            size_t start = i;
            bool is_double = false;
            if (sql[i] == '-') ++i;
            while (i < n && std::isdigit(static_cast<unsigned char>(sql[i]))) ++i;
            if (i < n && sql[i] == '.') {
                is_double = true;
                ++i;
                while (i < n && std::isdigit(static_cast<unsigned char>(sql[i]))) ++i;
            }
            out.push_back(Token(is_double ? TokenType::DOUBLE_LIT : TokenType::INT_LIT,
                                sql.substr(start, i - start), start));
            continue;
        }

        // Identifier / keyword
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t start = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(sql[i])) || sql[i] == '_')) {
                ++i;
            }
            out.push_back(Token(TokenType::IDENT, sql.substr(start, i - start), start));
            continue;
        }

        std::ostringstream oss;
        oss << "Unexpected character '" << c << "' at position " << i << ".";
        err = oss.str();
        return false;
    }

    out.push_back(Token(TokenType::END_OF_INPUT, "", n));
    return true;
}

const Token& SqlParser::peek() const {
    return tokens_[pos_ < tokens_.size() ? pos_ : tokens_.size() - 1];
}

const Token& SqlParser::advance() {
    const Token& tok = peek();
    if (pos_ + 1 < tokens_.size()) ++pos_;
    return tok;
}

bool SqlParser::match(TokenType t) {
    if (peek().type == t) {
        advance();
        return true;
    }
    return false;
}

bool SqlParser::match_keyword(const std::string& kw) {
    if (peek().type == TokenType::IDENT && to_upper(peek().text) == kw) {
        advance();
        return true;
    }
    return false;
}

bool SqlParser::expect_keyword(const std::string& kw, std::string& err) {
    if (match_keyword(kw)) return true;
    err = "Expected keyword '" + kw + "' but got '" + peek().text + "'.";
    return false;
}

bool SqlParser::expect_ident(std::string& out, std::string& err) {
    if (peek().type == TokenType::IDENT) {
        out = advance().text;
        return true;
    }
    err = "Expected identifier but got '" + peek().text + "'.";
    return false;
}

bool SqlParser::parse(const std::string& sql, ParsedStatement& out_stmt, std::string& err) {
    std::vector<Token> toks;
    if (!tokenize(sql, toks, err)) return false;
    if (toks.size() <= 1) {
        err = "Empty SQL statement.";
        return false;
    }
    SqlParser parser(toks);
    if (!parser.parse_statement(out_stmt, err)) return false;
    parser.match(TokenType::SEMICOLON);
    if (parser.peek().type != TokenType::END_OF_INPUT) {
        err = "Unexpected token '" + parser.peek().text + "' at end of statement.";
        return false;
    }
    return true;
}

bool SqlParser::parse_statement(ParsedStatement& stmt, std::string& err) {
    if (match_keyword("EXPLAIN")) {
        stmt.is_explain = true;
        if (!match_keyword("SELECT")) {
            err = "EXPLAIN currently supports SELECT statements.";
            return false;
        }
        return parse_select(stmt, err);
    }
    if (match_keyword("CREATE"))   return parse_create(stmt, err);
    if (match_keyword("DROP"))     return parse_drop(stmt, err);
    if (match_keyword("INSERT"))   return parse_insert(stmt, err);
    if (match_keyword("SELECT"))   return parse_select(stmt, err);
    if (match_keyword("UPDATE"))   return parse_update(stmt, err);
    if (match_keyword("DELETE"))   return parse_delete(stmt, err);
    if (match_keyword("SHOW"))     return parse_show(stmt, err);
    if (match_keyword("DESCRIBE") || match_keyword("DESC")) return parse_describe(stmt, err);

    err = "Unsupported SQL statement starting with '" + peek().text + "'.";
    return false;
}

bool SqlParser::parse_create(ParsedStatement& stmt, std::string& err) {
    if (match_keyword("TABLE")) {
        stmt.type = StmtType::CREATE_TABLE;
        if (!expect_ident(stmt.table_name, err)) return false;
        if (!match(TokenType::LPAREN)) {
            err = "Expected '(' after table name.";
            return false;
        }
        do {
            ColumnDef col;
            if (!expect_ident(col.name, err)) return false;
            std::string type_tok;
            if (!expect_ident(type_tok, err)) return false;
            std::string ut = to_upper(type_tok);
            if (ut == "INT" || ut == "INTEGER" || ut == "BIGINT") {
                col.type = ColumnType::INT;
            } else if (ut == "DOUBLE" || ut == "FLOAT" || ut == "REAL") {
                col.type = ColumnType::DOUBLE;
            } else if (ut == "TEXT" || ut == "VARCHAR" || ut == "CHAR" || ut == "STRING") {
                col.type = ColumnType::TEXT;
                // Optional VARCHAR(N) length specifier
                if (match(TokenType::LPAREN)) {
                    if (peek().type == TokenType::INT_LIT) advance();
                    if (!match(TokenType::RPAREN)) {
                        err = "Expected ')' after VARCHAR length.";
                        return false;
                    }
                }
            } else {
                err = "Unknown column type '" + type_tok + "'. Supported: INT, DOUBLE, TEXT/VARCHAR.";
                return false;
            }

            if (match_keyword("PRIMARY")) {
                if (!expect_keyword("KEY", err)) return false;
                col.is_primary_key = true;
                col.is_indexed = true;
            }
            stmt.columns.push_back(col);
        } while (match(TokenType::COMMA));

        if (!match(TokenType::RPAREN)) {
            err = "Expected ')' at end of CREATE TABLE column list.";
            return false;
        }
        return true;
    }

    if (match_keyword("INDEX")) {
        stmt.type = StmtType::CREATE_INDEX;
        if (!expect_ident(stmt.index_name, err)) return false;
        if (!expect_keyword("ON", err)) return false;
        if (!expect_ident(stmt.table_name, err)) return false;
        if (!match(TokenType::LPAREN)) {
            err = "Expected '(' before indexed column name.";
            return false;
        }
        if (!expect_ident(stmt.index_column, err)) return false;
        if (!match(TokenType::RPAREN)) {
            err = "Expected ')' after indexed column name.";
            return false;
        }
        return true;
    }

    err = "Expected TABLE or INDEX after CREATE.";
    return false;
}

bool SqlParser::parse_drop(ParsedStatement& stmt, std::string& err) {
    if (!expect_keyword("TABLE", err)) return false;
    stmt.type = StmtType::DROP_TABLE;
    return expect_ident(stmt.table_name, err);
}

bool SqlParser::parse_insert(ParsedStatement& stmt, std::string& err) {
    stmt.type = StmtType::INSERT;
    if (!expect_keyword("INTO", err)) return false;
    if (!expect_ident(stmt.table_name, err)) return false;

    if (match(TokenType::LPAREN)) {
        do {
            std::string col;
            if (!expect_ident(col, err)) return false;
            stmt.insert_columns.push_back(col);
        } while (match(TokenType::COMMA));
        if (!match(TokenType::RPAREN)) {
            err = "Expected ')' after column list in INSERT.";
            return false;
        }
    }

    if (!expect_keyword("VALUES", err)) return false;

    do {
        if (!match(TokenType::LPAREN)) {
            err = "Expected '(' to start VALUES tuple.";
            return false;
        }
        std::vector<Value> row_vals;
        do {
            Value v;
            if (!parse_literal(v, err)) return false;
            row_vals.push_back(v);
        } while (match(TokenType::COMMA));
        if (!match(TokenType::RPAREN)) {
            err = "Expected ')' to close VALUES tuple.";
            return false;
        }
        stmt.insert_rows.push_back(row_vals);
    } while (match(TokenType::COMMA));

    return true;
}

bool SqlParser::parse_select(ParsedStatement& stmt, std::string& err) {
    stmt.type = StmtType::SELECT;

    // Select items
    do {
        SelectItem item;
        if (match(TokenType::STAR)) {
            item.is_star = true;
            item.column = "*";
        } else {
            std::string name;
            if (!expect_ident(name, err)) return false;
            std::string upper = to_upper(name);
            if ((upper == "COUNT" || upper == "SUM" || upper == "AVG" || upper == "MIN" || upper == "MAX") &&
                match(TokenType::LPAREN)) {
                item.agg_func = upper;
                if (match(TokenType::STAR)) {
                    item.column = "*";
                } else {
                    if (!expect_ident(item.column, err)) return false;
                }
                if (!match(TokenType::RPAREN)) {
                    err = "Expected ')' after aggregate argument.";
                    return false;
                }
            } else {
                item.column = name;
            }
            if (match_keyword("AS")) {
                if (!expect_ident(item.alias, err)) return false;
            }
        }
        stmt.select_items.push_back(item);
    } while (match(TokenType::COMMA));

    if (!expect_keyword("FROM", err)) return false;
    if (!expect_ident(stmt.table_name, err)) return false;

    if (match_keyword("WHERE")) {
        if (!parse_where(stmt.where_conditions, err)) return false;
    }

    if (match_keyword("ORDER")) {
        if (!expect_keyword("BY", err)) return false;
        stmt.has_order_by = true;
        if (!expect_ident(stmt.order_by_col, err)) return false;
        if (match_keyword("DESC")) stmt.order_desc = true;
        else match_keyword("ASC");
    }

    if (match_keyword("LIMIT")) {
        if (peek().type != TokenType::INT_LIT) {
            err = "Expected non-negative integer after LIMIT.";
            return false;
        }
        long long lv = std::strtoll(advance().text.c_str(), nullptr, 10);
        if (lv < 0) {
            err = "LIMIT cannot be negative.";
            return false;
        }
        stmt.has_limit = true;
        stmt.limit_value = static_cast<size_t>(lv);
    }

    return true;
}

bool SqlParser::parse_update(ParsedStatement& stmt, std::string& err) {
    stmt.type = StmtType::UPDATE;
    if (!expect_ident(stmt.table_name, err)) return false;
    if (!expect_keyword("SET", err)) return false;

    do {
        Assignment a;
        if (!expect_ident(a.column, err)) return false;
        if (!match(TokenType::EQ)) {
            err = "Expected '=' in UPDATE SET clause.";
            return false;
        }
        if (!parse_literal(a.value, err)) return false;
        stmt.assignments.push_back(a);
    } while (match(TokenType::COMMA));

    if (match_keyword("WHERE")) {
        if (!parse_where(stmt.where_conditions, err)) return false;
    }
    return true;
}

bool SqlParser::parse_delete(ParsedStatement& stmt, std::string& err) {
    stmt.type = StmtType::DELETE_STMT;
    if (!expect_keyword("FROM", err)) return false;
    if (!expect_ident(stmt.table_name, err)) return false;
    if (match_keyword("WHERE")) {
        if (!parse_where(stmt.where_conditions, err)) return false;
    }
    return true;
}

bool SqlParser::parse_show(ParsedStatement& stmt, std::string& err) {
    if (match_keyword("TABLES")) {
        stmt.type = StmtType::SHOW_TABLES;
        return true;
    }
    if (match_keyword("INDEXES") || match_keyword("INDEX")) {
        stmt.type = StmtType::SHOW_INDEXES;
        if (match_keyword("FROM") || match_keyword("ON")) {
            if (!expect_ident(stmt.table_name, err)) return false;
        }
        return true;
    }
    err = "Expected TABLES or INDEXES after SHOW.";
    return false;
}

bool SqlParser::parse_describe(ParsedStatement& stmt, std::string& err) {
    stmt.type = StmtType::DESCRIBE;
    return expect_ident(stmt.table_name, err);
}

bool SqlParser::parse_where(std::vector<Condition>& out_conds, std::string& err) {
    std::string connector;
    do {
        Condition cond;
        cond.connector = connector;
        if (!expect_ident(cond.column, err)) return false;

        if (match(TokenType::EQ))        cond.op = CondOp::EQ;
        else if (match(TokenType::NEQ))  cond.op = CondOp::NEQ;
        else if (match(TokenType::LT))   cond.op = CondOp::LT;
        else if (match(TokenType::LTE))  cond.op = CondOp::LTE;
        else if (match(TokenType::GT))   cond.op = CondOp::GT;
        else if (match(TokenType::GTE))  cond.op = CondOp::GTE;
        else if (match_keyword("BETWEEN")) {
            cond.op = CondOp::BETWEEN;
            if (!parse_literal(cond.value, err)) return false;
            if (!expect_keyword("AND", err)) return false;
            if (!parse_literal(cond.value2, err)) return false;
            out_conds.push_back(cond);
            if (match_keyword("AND")) connector = "AND";
            else if (match_keyword("OR")) connector = "OR";
            else break;
            continue;
        } else if (match_keyword("LIKE")) {
            cond.op = CondOp::LIKE;
        } else {
            err = "Expected comparison operator in WHERE clause, got '" + peek().text + "'.";
            return false;
        }

        if (!parse_literal(cond.value, err)) return false;
        out_conds.push_back(cond);

        if (match_keyword("AND")) connector = "AND";
        else if (match_keyword("OR")) connector = "OR";
        else break;
    } while (true);

    return true;
}

bool SqlParser::parse_literal(Value& out_val, std::string& err) {
    if (match_keyword("NULL")) {
        out_val = Value::make_null();
        return true;
    }
    const Token& tok = peek();
    if (tok.type == TokenType::INT_LIT) {
        advance();
        out_val = Value::make_int(std::strtoll(tok.text.c_str(), nullptr, 10));
        return true;
    }
    if (tok.type == TokenType::DOUBLE_LIT) {
        advance();
        out_val = Value::make_double(std::strtod(tok.text.c_str(), nullptr));
        return true;
    }
    if (tok.type == TokenType::STRING_LIT) {
        advance();
        out_val = Value::make_text(tok.text);
        return true;
    }
    err = "Expected literal value (INT, DOUBLE, 'TEXT', or NULL), got '" + tok.text + "'.";
    return false;
}

} // namespace minidb
