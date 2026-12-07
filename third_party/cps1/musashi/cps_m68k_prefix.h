/* CPS1 Musashi M68K 符号前缀隔离头文件，防止与 gwenesis 的 M68K 核心冲突 */
#ifndef CPS_M68K_PREFIX_H
#define CPS_M68K_PREFIX_H

#define m68k_context_size                    cps_m68k_context_size
#define m68k_cycles_remaining                cps_m68k_cycles_remaining
#define m68k_cycles_run                      cps_m68k_cycles_run
#define m68k_end_timeslice                   cps_m68k_end_timeslice
#define m68k_execute                         cps_m68k_execute
#define m68k_get_context                     cps_m68k_get_context
#define m68k_get_reg                         cps_m68k_get_reg
#define m68k_get_virq                        cps_m68k_get_virq
#define m68k_init                            cps_m68k_init
#define m68k_modify_timeslice                cps_m68k_modify_timeslice
#define m68k_pulse_bus_error                 cps_m68k_pulse_bus_error
#define m68k_pulse_halt                      cps_m68k_pulse_halt
#define m68k_pulse_reset                     cps_m68k_pulse_reset
#define m68k_set_bkpt_ack_callback           cps_m68k_set_bkpt_ack_callback
#define m68k_set_cmpild_instr_callback       cps_m68k_set_cmpild_instr_callback
#define m68k_set_context                     cps_m68k_set_context
#define m68k_set_cpu_type                    cps_m68k_set_cpu_type
#define m68k_set_fc_callback                 cps_m68k_set_fc_callback
#define m68k_set_illg_instr_callback         cps_m68k_set_illg_instr_callback
#define m68k_set_instr_hook_callback         cps_m68k_set_instr_hook_callback
#define m68k_set_int_ack_callback            cps_m68k_set_int_ack_callback
#define m68k_set_irq                         cps_m68k_set_irq
#define m68k_set_pc_changed_callback         cps_m68k_set_pc_changed_callback
#define m68k_set_reg                         cps_m68k_set_reg
#define m68k_set_reset_instr_callback        cps_m68k_set_reset_instr_callback
#define m68k_set_rte_instr_callback          cps_m68k_set_rte_instr_callback
#define m68k_set_tas_instr_callback          cps_m68k_set_tas_instr_callback
#define m68k_set_trap_instr_callback         cps_m68k_set_trap_instr_callback
#define m68k_set_virq                        cps_m68k_set_virq
#define m68k_is_valid_instruction            cps_m68k_is_valid_instruction
#define m68k_disassemble                     cps_m68k_disassemble
#define m68k_disassemble_raw                 cps_m68k_disassemble_raw

#define m68ki_address_space                  cps_m68ki_address_space
#define m68ki_aerr_address                   cps_m68ki_aerr_address
#define m68ki_aerr_fc                        cps_m68ki_aerr_fc
#define m68ki_aerr_write_mode                cps_m68ki_aerr_write_mode
#define m68ki_bus_error_jmp_buf              cps_m68ki_bus_error_jmp_buf
#define m68ki_cpu                            cps_m68ki_cpu
#define m68ki_cpu_names                      cps_m68ki_cpu_names
#define m68ki_ea_idx_cycle_table             cps_m68ki_ea_idx_cycle_table
#define m68ki_exception_cycle_table          cps_m68ki_exception_cycle_table
#define m68ki_initial_cycles                 cps_m68ki_initial_cycles
#define m68ki_remaining_cycles               cps_m68ki_remaining_cycles
#define m68ki_shift_16_table                 cps_m68ki_shift_16_table
#define m68ki_shift_32_table                 cps_m68ki_shift_32_table
#define m68ki_shift_8_table                  cps_m68ki_shift_8_table
#define m68ki_tracing                        cps_m68ki_tracing
#define m68ki_build_opcode_table             cps_m68ki_build_opcode_table
#define m68ki_instruction_jump_table         cps_m68ki_instruction_jump_table
#define m68ki_cycles                         cps_m68ki_cycles

#endif /* CPS_M68K_PREFIX_H */
