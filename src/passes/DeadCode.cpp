#include "DeadCode.hpp"
#include "Instruction.hpp"
#include "logging.hpp"
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>


// 处理流程：两趟处理，mark 标记有用变量，sweep 删除无用指令
void DeadCode::run() {
    bool changed{};
    func_info->run();
    do {
        changed = false;
        for (auto &F : m_->get_functions()) {
            auto func = &F;
            changed |= clear_basic_blocks(func);
            mark(func);
            changed |= sweep(func);
        }
    } while (changed);
    LOG_INFO << "dead code pass erased " << ins_count << " instructions";
}

bool DeadCode::clear_basic_blocks(Function *func) {
    bool changed = 0;
    std::vector<BasicBlock *> to_erase;
    for (auto &bb1 : func->get_basic_blocks()) {
        auto bb = &bb1;
        if(bb->get_pre_basic_blocks().empty() && bb != func->get_entry_block()) {
            to_erase.push_back(bb);
            changed = 1;
        }
    }
    for (auto &bb : to_erase) {
        bb->erase_from_parent();
        delete bb;
    }
    return changed;
}

void DeadCode::mark(Function *func) {
    std::vector<Instruction *> worklist;

    for (auto &bb : func->get_basic_blocks()) {
        for (auto &ins : bb.get_instructions()) {
            if (is_critical(&ins)) {
                worklist.push_back(&ins);
            }
        }
    }

    while (!worklist.empty()) {
        auto ins = worklist.back();
        worklist.pop_back();

        if (marked[ins]) {
            continue;
        }

        marked[ins] = true;

        for (auto op : ins->get_operands()) {
            if (auto op_ins = dynamic_cast<Instruction *>(op)) {
                if (!marked[op_ins]) {
                    worklist.push_back(op_ins);
                }
            }
        }

    }
}

void DeadCode::mark(Instruction *ins) {
    if (marked[ins]) return;
    marked[ins] = true;
    for (auto op : ins->get_operands()) {
        if (auto op_ins = dynamic_cast<Instruction *>(op)) {
            mark(op_ins);
        }
    }
}

bool DeadCode::sweep(Function *func) {
    std::vector<Instruction *> wait_del{};

    // 1. 收集所有未被标记的指令
    for (auto &bb : func->get_basic_blocks()) {
        for (auto &ins : bb.get_instructions()) {
            // 确保我们获取的是 Instruction 指针
            Instruction *ins_ptr = &ins;
            // 如果指令没有被标记，且不是关键指令，则加入删除列表
            if (!marked[ins_ptr] && !is_critical(ins_ptr)) {
                wait_del.push_back(ins_ptr);
            }
        }
    }

    // 2. 执行删除（从后往前删除，避免迭代器失效）
    for (auto it = wait_del.rbegin(); it != wait_del.rend(); ++it) {
        auto ins = *it;
        
        // 从操作数的使用列表中移除当前指令，需要传入参数索引
        for (int i = 0; i < ins->get_num_operand(); i++) {
            auto op = ins->get_operand(i);
            op->remove_use(ins, i);  // 传入参数索引 i
        }
        
        // 从基本块中删除指令
        ins->get_parent()->remove_instr(ins);
        ins_count++;
    }

    // 清空标记，为下一轮准备
    marked.clear();
    
    return !wait_del.empty(); // changed
}

bool DeadCode::is_critical(Instruction *ins) {
    auto opcode = ins->get_instr_type();
    
    if (ins->isTerminator()) {
        return true;
    }
    
    if (opcode == Instruction::OpID::store) {
        return true;
    }
    
    if (opcode == Instruction::OpID::ret) {
        return true;
    }
    
    if (opcode == Instruction::OpID::call) {
        return true;
    }
    
    if (opcode == Instruction::OpID::phi) {
        return true;
    }

    return false;
}

void DeadCode::sweep_globally() {
    std::vector<Function *> unused_funcs;
    std::vector<GlobalVariable *> unused_globals;
    for (auto &f_r : m_->get_functions()) {
        if (f_r.get_use_list().size() == 0 and f_r.get_name() != "main")
            unused_funcs.push_back(&f_r);
    }
    for (auto &glob_var_r : m_->get_global_variable()) {
        if (glob_var_r.get_use_list().size() == 0)
            unused_globals.push_back(&glob_var_r);
    }
    // changed |= unused_funcs.size() or unused_globals.size();
    for (auto func : unused_funcs)
        m_->get_functions().erase(func);
    for (auto glob : unused_globals)
        m_->get_global_variable().erase(glob);
}
