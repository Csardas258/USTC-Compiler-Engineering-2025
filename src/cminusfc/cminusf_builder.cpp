#include "cminusf_builder.hpp"
#include "BasicBlock.hpp"
#include "Constant.hpp"
#include "GlobalVariable.hpp"
#include "Type.hpp"
#include "Value.hpp"
#include "ast.hpp"

#define CONST_FP(num) ConstantFP::get((float)num, module.get())
#define CONST_INT(num) ConstantInt::get(num, module.get())

// types
Type *VOID_T;
Type *INT1_T;
Type *INT32_T;
Type *INT32PTR_T;
Type *FLOAT_T;
Type *FLOATPTR_T;

bool promote(IRBuilder *builder, Value **l_val_p, Value **r_val_p) {
    bool is_int = false;
    auto &l_val = *l_val_p;
    auto &r_val = *r_val_p;
    if (l_val->get_type() == r_val->get_type()) {
        is_int = l_val->get_type()->is_integer_type();
    } else {
        if (l_val->get_type()->is_integer_type()) {
            l_val = builder->create_sitofp(l_val, FLOAT_T);
        } else {
            r_val = builder->create_sitofp(r_val, FLOAT_T);
        }
    }
    return is_int;
}

/*
 * use CMinusfBuilder::Scope to construct scopes
 * scope.enter: enter a new scope
 * scope.exit: exit current scope
 * scope.push: add a new binding to current scope
 * scope.find: find and return the value bound to the name
 */

Value* CminusfBuilder::visit(ASTProgram &node) {
    VOID_T = module->get_void_type();
    INT1_T = module->get_int1_type();
    INT32_T = module->get_int32_type();
    INT32PTR_T = module->get_int32_ptr_type();
    FLOAT_T = module->get_float_type();
    FLOATPTR_T = module->get_float_ptr_type();

    Value *ret_val = nullptr;
    for (auto &decl : node.declarations) {
        ret_val = decl->accept(*this);
    }
    return ret_val;
}

Value* CminusfBuilder::visit(ASTNum &node) {
    if (node.type == TYPE_INT) {
        return CONST_INT(node.i_val);
    }
    return CONST_FP(node.f_val);
}

Value* CminusfBuilder::visit(ASTVarDeclaration &node) {
    // 1. check llvm type of variable
    Type *var_type;
    if (node.type == TYPE_INT) {
        var_type = INT32_T;
    } else {
        var_type = FLOAT_T;
    }

    // 2. check single var or array
    if (node.num != nullptr) {
        // get array size
        int array_size = node.num->i_val;
        // create llvm array type
        var_type = ArrayType::get(var_type, array_size);
    }

    // 3. allocate memory according to scope
    if (scope.in_global()) {
        // global
        // create a global var 0 initalizer
        Constant *init = ConstantZero::get(var_type, module.get());
        // create global var
        auto *global_var = GlobalVariable::create(
            node.id,
            module.get(),
            var_type,
            false,
            init
        );
        scope.push(node.id, global_var);
        return global_var;
    } else {
        // local
        // use alloca inst to alloc mem on frame of cur func
        auto *local_var_alloc = builder->create_alloca(var_type);
        scope.push(node.id, local_var_alloc);
        return local_var_alloc;
    }
    return nullptr;
}

Value* CminusfBuilder::visit(ASTFunDeclaration &node) {
    FunctionType *fun_type;
    Type *ret_type;
    std::vector<Type *> param_types;
    if (node.type == TYPE_INT)
        ret_type = INT32_T;
    else if (node.type == TYPE_FLOAT)
        ret_type = FLOAT_T;
    else
        ret_type = VOID_T;

    for (auto &param : node.params) {
        if (param->type == TYPE_INT) {
            if (param->isarray) {
                param_types.push_back(INT32PTR_T);
            } else {
                param_types.push_back(INT32_T);
            }
        } else {
            if (param->isarray) {
                param_types.push_back(FLOATPTR_T);
            } else {
                param_types.push_back(FLOAT_T);
            }
        }
    }

    fun_type = FunctionType::get(ret_type, param_types);
    auto func = Function::create(fun_type, node.id, module.get());
    scope.push(node.id, func);
    context.func = func;
    auto funBB = BasicBlock::create(module.get(), "entry", func);
    builder->set_insert_point(funBB);
    scope.enter();
    context.pre_enter_scope = true;
    std::vector<Value *> args;
    for (auto &arg : func->get_args()) {
        args.push_back(&arg);
    }
    for (unsigned int i = 0; i < node.params.size(); ++i) {
        auto* param_i = node.params[i]->accept(*this);
        args[i]->set_name(node.params[i]->id);
        builder->create_store(args[i], param_i);
        scope.push(args[i]->get_name(), param_i);
    }
    node.compound_stmt->accept(*this);
    if (!builder->get_insert_block()->is_terminated()) 
    {
        if (context.func->get_return_type()->is_void_type())
            builder->create_void_ret();
        else if (context.func->get_return_type()->is_float_type())
            builder->create_ret(CONST_FP(0.));
        else
            builder->create_ret(CONST_INT(0));
    }
    scope.exit();
    return nullptr;
}

Value* CminusfBuilder::visit(ASTParam &node) {
    Type *param_llvm_type;

    if (node.type == TYPE_INT) {
        if (node.isarray) {
            param_llvm_type = INT32PTR_T;
        } else {
            param_llvm_type = INT32_T;
        }
    } else {
        if (node.isarray) {
            param_llvm_type = FLOATPTR_T;
        } else {
            param_llvm_type = FLOAT_T;
        }
    }

    auto alloca_inst = builder->create_alloca(param_llvm_type);

    return alloca_inst;
}

Value* CminusfBuilder::visit(ASTCompoundStmt &node) {
    // enter the scope
    scope.enter();
    
    for (auto &decl : node.local_declarations) {
        decl->accept(*this);
    }

    for (auto &stmt : node.statement_list) {
        stmt->accept(*this);
        if (builder->get_insert_block()->is_terminated())
            break;
    }

    scope.exit();

    return nullptr;
}

Value* CminusfBuilder::visit(ASTExpressionStmt &node) {
    if (node.expression != nullptr) {
        return node.expression->accept(*this);
    }
    return nullptr;
}

Value* CminusfBuilder::visit(ASTSelectionStmt &node) {
    auto *ret_val = node.expression->accept(*this);
    auto *trueBB = BasicBlock::create(module.get(), "", context.func);
    BasicBlock *falseBB{};
    auto *contBB = BasicBlock::create(module.get(), "", context.func);
    Value *cond_val = nullptr;
    if (ret_val->get_type()->is_integer_type()) {
        if (ret_val->get_type() == INT1_T) {
            ret_val = builder->create_zext(ret_val, INT32_T);
        }
        cond_val = builder->create_icmp_ne(ret_val, CONST_INT(0));
    } else {
        cond_val = builder->create_fcmp_ne(ret_val, CONST_FP(0.));
    }

    if (node.else_statement == nullptr) {
        builder->create_cond_br(cond_val, trueBB, contBB);
    } else {
        falseBB = BasicBlock::create(module.get(), "", context.func);
        builder->create_cond_br(cond_val, trueBB, falseBB);
    }
    builder->set_insert_point(trueBB);
    node.if_statement->accept(*this);

    if (not builder->get_insert_block()->is_terminated()) {
        builder->create_br(contBB);
    }

    if (node.else_statement == nullptr) {
        // falseBB->erase_from_parent(); // did not clean up memory
    } else {
        builder->set_insert_point(falseBB);
        node.else_statement->accept(*this);
        if (not builder->get_insert_block()->is_terminated()) {
            builder->create_br(contBB);
        }
    }

    builder->set_insert_point(contBB);
    return nullptr;
}

Value* CminusfBuilder::visit(ASTIterationStmt &node) {
    // 1. get cur func
    Function *func = builder->get_insert_block()->get_parent();

    // 2. gen unique name
    static int while_counter = 0;
    while_counter++;
    std::string cond_label = "while.cond." + std::to_string(while_counter);
    std::string body_label = "while.body." + std::to_string(while_counter);
    std::string after_label = "while.after." + std::to_string(while_counter);

    BasicBlock *CondBB = BasicBlock::create(
        module.get(), 
        cond_label,
        func
    );
    BasicBlock *LoopBB = BasicBlock::create(
        module.get(),
        body_label,
        func
    );
    BasicBlock *AfterBB = BasicBlock::create(
        module.get(),
        after_label,
        func
    );

    // 3. jump to cond bb
    builder->create_br(CondBB);

    // 4. gen code for CondBB
    builder->set_insert_point(CondBB);

    // 4.1 cal value of cond expr
    Value *cond_val = node.expression->accept(*this);

    // 4.2 cmp 0 with cond -> bool
    Value *is_true;
    if (cond_val->get_type()->is_integer_type()) {
        // int: cond != 0
        if (cond_val->get_type()->is_int1_type()) {
            cond_val = builder->create_zext(cond_val, INT32_T);
        }
        is_true = builder->create_icmp_ne(cond_val, CONST_INT(0));
    } else {
        // float: cond != 0.0
        is_true = builder->create_fcmp_ne(cond_val, CONST_FP(0.0));
    }

    // 4.3 create conditional branch
    builder->create_cond_br(is_true, LoopBB, AfterBB);

    // 5. gen code for LoopBB
    builder->set_insert_point(LoopBB);

    // 5.1 exec loop stat
    node.statement->accept(*this);

    // 5.2 after exec, jump to condBB
    if (builder->get_insert_block() && !builder->get_insert_block()->is_terminated()) {
        builder->create_br(CondBB);
    }

    // 6. set afterBB
    builder->set_insert_point(AfterBB);

    return nullptr;
}

Value* CminusfBuilder::visit(ASTReturnStmt &node) {
    if (node.expression == nullptr) {
        builder->create_void_ret();
    } else {
        auto *fun_ret_type =
            context.func->get_function_type()->get_return_type();
        auto *ret_val = node.expression->accept(*this);
        if (fun_ret_type != ret_val->get_type()) {
            if (fun_ret_type->is_integer_type()) {
                ret_val = builder->create_fptosi(ret_val, INT32_T);
            } else {
                ret_val = builder->create_sitofp(ret_val, FLOAT_T);
            }
        }

        builder->create_ret(ret_val);
    }

    return nullptr;
}

Value* CminusfBuilder::visit(ASTVar &node) {
    Value* baseAddr = this->scope.find(node.id);
    Type* alloctype = nullptr;
    
    if(baseAddr->is<AllocaInst>()) {
        alloctype = baseAddr->as<AllocaInst>()->get_alloca_type();
    } else {
        alloctype = baseAddr->as<GlobalVariable>()->get_type()->get_pointer_element_type();
    }

    if(node.expression) {
        bool original_require_lvalue = context.require_lvalue;
        context.require_lvalue = false;
        auto idx = node.expression->accept(*this);
        context.require_lvalue = original_require_lvalue;

        if (idx->get_type()->is_float_type()) {
            idx = builder->create_fptosi(idx, INT32_T);
        } else if(idx->get_type()->is_int1_type()){
            idx = builder->create_zext(idx, INT32_T);
        }
        auto right_bb = BasicBlock::create(module.get(), "", context.func);
        auto wrong_bb = BasicBlock::create(module.get(), "", context.func);
        
        auto cond_neg = builder->create_icmp_ge(idx, CONST_INT(0));
        builder->create_cond_br(cond_neg,right_bb, wrong_bb);

        auto wrong = scope.find("neg_idx_except");
        builder->set_insert_point(wrong_bb);
        builder->create_call(wrong, {});
        builder->create_br(right_bb);
        builder->set_insert_point(right_bb);
        
        if(context.require_lvalue) {
            if(alloctype->is_pointer_type()) {
                baseAddr = builder->create_load(baseAddr);
                baseAddr = builder->create_gep(baseAddr,{idx});
            } else if(alloctype->is_array_type()){ 
                baseAddr = builder->create_gep(baseAddr,{CONST_INT(0),idx});
            }
            context.require_lvalue = false;
            return baseAddr;
        } else {
            if(alloctype->is_pointer_type()){
                baseAddr = builder->create_load(baseAddr);
                baseAddr = builder->create_gep(baseAddr,{idx});
            } else if(alloctype->is_array_type()){ 
                baseAddr = builder->create_gep(baseAddr,{CONST_INT(0),idx});
            }
            baseAddr = builder->create_load(baseAddr);
            return baseAddr;
        }
    } else {
        if (context.require_lvalue) {
            context.require_lvalue = false;
            return baseAddr;
            // return builder->create_gep(baseAddr, {CONST_INT(0)});
        } else {
            if(alloctype->is_array_type()){
                return builder->create_gep(baseAddr, {CONST_INT(0),CONST_INT(0)});
            } else {
                return builder->create_load(baseAddr);
            }
            
        }
    }
    return nullptr;
}

Value* CminusfBuilder::visit(ASTAssignExpression &node) {
    auto *expr_result = node.expression->accept(*this);
    context.require_lvalue = true;
    auto *var_addr = node.var->accept(*this);
    auto var_type = var_addr->get_type()->get_pointer_element_type();
    if (var_type != expr_result->get_type()) {
        if (var_type == INT32_T) {
            if (expr_result->get_type() == FLOAT_T)
            expr_result = builder->create_fptosi(expr_result, INT32_T);
            else
            expr_result = builder->create_zext(expr_result, INT32_T);
        } else {
            expr_result = builder->create_sitofp(expr_result, FLOAT_T);
        }
    }
    builder->create_store(expr_result, var_addr);
    return expr_result;
}

Value* CminusfBuilder::visit(ASTSimpleExpression &node) {
    // 1. Base Case: No cmp ops
    if (node.additive_expression_r == nullptr) {
        return node.additive_expression_l->accept(*this);
    }

    // 2. Cmp Case: Eval both l&rhs
    Value *lhs = node.additive_expression_l->accept(*this);
    Value *rhs = node.additive_expression_r->accept(*this);

    // Basic error check
    if (lhs == nullptr || rhs == nullptr) {
        // Log an error
        return nullptr;
    }

    // 3. Align types(Type Unification)
    Type *lhs_type = lhs->get_type();
    Type *rhs_type = rhs->get_type();

    if (lhs_type != rhs_type) {
        if (lhs_type->is_float_type() || rhs_type->is_float_type()) {
            if (!lhs_type->is_float_type()) {
                lhs = builder->create_sitofp(lhs, FLOAT_T);
            } else {
                rhs = builder->create_sitofp(rhs, FLOAT_T);
            }
        } else if (lhs_type->is_int32_type() || rhs_type->is_int32_type()) {
            if (!lhs_type->is_int32_type()) {
                lhs = builder->create_zext(lhs, INT32_T);
            } else {
                rhs = builder->create_zext(rhs, INT32_T);
            }
        } else {
            assert(lhs_type != rhs_type && "Incompatible types for comparison.\n");
        }
    } else if (lhs_type->is_int1_type() && rhs_type->is_int1_type()) {
        lhs = builder->create_zext(lhs, INT32_T);
        rhs = builder->create_zext(rhs, INT32_T);
    }

    // 4. Determine the type of cmp (i or f)
    bool is_int = lhs->get_type()->is_integer_type();
    bool is_float = lhs->get_type()->is_float_type();

    // 5. Gen correct cmp inst based on op and type
    if (is_int) {
        switch (node.op) {
            case OP_LT: // <
                return builder->create_icmp_lt(lhs, rhs);
            case OP_LE:
                return builder->create_icmp_le(lhs, rhs);
            case OP_GT:
                return builder->create_icmp_gt(lhs, rhs);
            case OP_EQ:
                return builder->create_icmp_eq(lhs, rhs);
            case OP_NEQ:
                return builder->create_icmp_ne(lhs, rhs);
            case OP_GE:
                return builder->create_icmp_ge(lhs, rhs);
        }
    } else if (is_float) {
        switch (node.op) {
            case OP_LT: // <
                return builder->create_fcmp_lt(lhs, rhs);
            case OP_LE:
                return builder->create_fcmp_le(lhs, rhs);
            case OP_GT:
                return builder->create_fcmp_gt(lhs, rhs);
            case OP_EQ:
                return builder->create_fcmp_eq(lhs, rhs);
            case OP_NEQ:
                return builder->create_fcmp_ne(lhs, rhs);
            case OP_GE:
                return builder->create_fcmp_ge(lhs, rhs);
        }
    }


    return nullptr;
}

Value* CminusfBuilder::visit(ASTAdditiveExpression &node) {
    if (node.additive_expression == nullptr) {
        return node.term->accept(*this);
    }

    auto *l_val = node.additive_expression->accept(*this);
    auto *r_val = node.term->accept(*this);
    bool is_int = promote(&*builder, &l_val, &r_val);
    Value *ret_val = nullptr;
    switch (node.op) {
    case OP_PLUS:
        if (is_int) {
            ret_val = builder->create_iadd(l_val, r_val);
        } else {
            ret_val = builder->create_fadd(l_val, r_val);
        }
        break;
    case OP_MINUS:
        if (is_int) {
            ret_val = builder->create_isub(l_val, r_val);
        } else {
            ret_val = builder->create_fsub(l_val, r_val);
        }
        break;
    }
    return ret_val;
}

Value* CminusfBuilder::visit(ASTTerm &node) {
    if (node.term == nullptr) {
        return node.factor->accept(*this);
    }

    auto *l_val = node.term->accept(*this);
    auto *r_val = node.factor->accept(*this);
    bool is_int = promote(&*builder, &l_val, &r_val);

    Value *ret_val = nullptr;
    switch (node.op) {
    case OP_MUL:
        if (is_int) {
            ret_val = builder->create_imul(l_val, r_val);
        } else {
            ret_val = builder->create_fmul(l_val, r_val);
        }
        break;
    case OP_DIV:
        if (is_int) {
            ret_val = builder->create_isdiv(l_val, r_val);
        } else {
            ret_val = builder->create_fdiv(l_val, r_val);
        }
        break;
    }
    return ret_val;
}

Value* CminusfBuilder::visit(ASTCall &node) {
    auto *func = dynamic_cast<Function *>(scope.find(node.id));
    assert(func && "Identifier is not a function");

    std::vector<Value *> args;
    auto param_type_iter = func->get_function_type()->param_begin();
    
    for (auto &arg : node.args) {
        auto *arg_val = arg->accept(*this);
        if (!arg_val) return nullptr;

        Type *expected_type = *param_type_iter;
        Type *actual_type = arg_val->get_type();

        if (actual_type != expected_type) {
            if (actual_type->is_int1_type() && 
                expected_type->is_int32_type()) {
                // Handle i1(bool) -> i32 situation
                arg_val = builder->create_zext(arg_val, INT32_T);
            } else if (actual_type->is_int32_type() && 
                expected_type->is_float_type()) {
                // Handle i32 -> float
                arg_val = builder->create_sitofp(arg_val, FLOAT_T);
            } else if (actual_type->is_float_type() &&
                expected_type->is_int32_type()) {
                arg_val = builder->create_fptosi(arg_val, INT32_T);
            }
        }

        args.push_back(arg_val);
        param_type_iter++;
    }

    return builder->create_call(static_cast<Function *>(func), args);
}
