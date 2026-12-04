/* Auto-generated QuickJS 2020-07-05 (BC_VERSION=1) compatibility tables */
#define BC_V1_FIRST_ATOM 209

static JSAtom js_bc_v1_idx_to_atom(JSContext *ctx, uint32_t idx)
{
    switch (idx) {
    case 0: return JS_ATOM_NULL;
    case 1: return JS_DupAtom(ctx, JS_ATOM_null);
    case 2: return JS_DupAtom(ctx, JS_ATOM_false);
    case 3: return JS_DupAtom(ctx, JS_ATOM_true);
    case 4: return JS_DupAtom(ctx, JS_ATOM_if);
    case 5: return JS_DupAtom(ctx, JS_ATOM_else);
    case 6: return JS_DupAtom(ctx, JS_ATOM_return);
    case 7: return JS_DupAtom(ctx, JS_ATOM_var);
    case 8: return JS_DupAtom(ctx, JS_ATOM_this);
    case 9: return JS_DupAtom(ctx, JS_ATOM_delete);
    case 10: return JS_DupAtom(ctx, JS_ATOM_void);
    case 11: return JS_DupAtom(ctx, JS_ATOM_typeof);
    case 12: return JS_DupAtom(ctx, JS_ATOM_new);
    case 13: return JS_DupAtom(ctx, JS_ATOM_in);
    case 14: return JS_DupAtom(ctx, JS_ATOM_instanceof);
    case 15: return JS_DupAtom(ctx, JS_ATOM_do);
    case 16: return JS_DupAtom(ctx, JS_ATOM_while);
    case 17: return JS_DupAtom(ctx, JS_ATOM_for);
    case 18: return JS_DupAtom(ctx, JS_ATOM_break);
    case 19: return JS_DupAtom(ctx, JS_ATOM_continue);
    case 20: return JS_DupAtom(ctx, JS_ATOM_switch);
    case 21: return JS_DupAtom(ctx, JS_ATOM_case);
    case 22: return JS_DupAtom(ctx, JS_ATOM_default);
    case 23: return JS_DupAtom(ctx, JS_ATOM_throw);
    case 24: return JS_DupAtom(ctx, JS_ATOM_try);
    case 25: return JS_DupAtom(ctx, JS_ATOM_catch);
    case 26: return JS_DupAtom(ctx, JS_ATOM_finally);
    case 27: return JS_DupAtom(ctx, JS_ATOM_function);
    case 28: return JS_DupAtom(ctx, JS_ATOM_debugger);
    case 29: return JS_DupAtom(ctx, JS_ATOM_with);
    case 30: return JS_DupAtom(ctx, JS_ATOM_class);
    case 31: return JS_DupAtom(ctx, JS_ATOM_const);
    case 32: return JS_DupAtom(ctx, JS_ATOM_enum);
    case 33: return JS_DupAtom(ctx, JS_ATOM_export);
    case 34: return JS_DupAtom(ctx, JS_ATOM_extends);
    case 35: return JS_DupAtom(ctx, JS_ATOM_import);
    case 36: return JS_DupAtom(ctx, JS_ATOM_super);
    case 37: return JS_DupAtom(ctx, JS_ATOM_implements);
    case 38: return JS_DupAtom(ctx, JS_ATOM_interface);
    case 39: return JS_DupAtom(ctx, JS_ATOM_let);
    case 40: return JS_DupAtom(ctx, JS_ATOM_package);
    case 41: return JS_DupAtom(ctx, JS_ATOM_private);
    case 42: return JS_DupAtom(ctx, JS_ATOM_protected);
    case 43: return JS_DupAtom(ctx, JS_ATOM_public);
    case 44: return JS_DupAtom(ctx, JS_ATOM_static);
    case 45: return JS_DupAtom(ctx, JS_ATOM_yield);
    case 46: return JS_DupAtom(ctx, JS_ATOM_await);
    case 47: return JS_DupAtom(ctx, JS_ATOM_empty_string);
    case 48: return JS_DupAtom(ctx, JS_ATOM_length);
    case 49: return JS_DupAtom(ctx, JS_ATOM_fileName);
    case 50: return JS_DupAtom(ctx, JS_ATOM_lineNumber);
    case 51: return JS_DupAtom(ctx, JS_ATOM_message);
    case 52: return JS_DupAtom(ctx, JS_ATOM_errors);
    case 53: return JS_DupAtom(ctx, JS_ATOM_stack);
    case 54: return JS_DupAtom(ctx, JS_ATOM_name);
    case 55: return JS_DupAtom(ctx, JS_ATOM_toString);
    case 56: return JS_DupAtom(ctx, JS_ATOM_toLocaleString);
    case 57: return JS_DupAtom(ctx, JS_ATOM_valueOf);
    case 58: return JS_DupAtom(ctx, JS_ATOM_eval);
    case 59: return JS_DupAtom(ctx, JS_ATOM_prototype);
    case 60: return JS_DupAtom(ctx, JS_ATOM_constructor);
    case 61: return JS_DupAtom(ctx, JS_ATOM_configurable);
    case 62: return JS_DupAtom(ctx, JS_ATOM_writable);
    case 63: return JS_DupAtom(ctx, JS_ATOM_enumerable);
    case 64: return JS_DupAtom(ctx, JS_ATOM_value);
    case 65: return JS_DupAtom(ctx, JS_ATOM_get);
    case 66: return JS_DupAtom(ctx, JS_ATOM_set);
    case 67: return JS_DupAtom(ctx, JS_ATOM_of);
    case 68: return JS_DupAtom(ctx, JS_ATOM___proto__);
    case 69: return JS_DupAtom(ctx, JS_ATOM_undefined);
    case 70: return JS_DupAtom(ctx, JS_ATOM_number);
    case 71: return JS_DupAtom(ctx, JS_ATOM_boolean);
    case 72: return JS_DupAtom(ctx, JS_ATOM_string);
    case 73: return JS_DupAtom(ctx, JS_ATOM_object);
    case 74: return JS_DupAtom(ctx, JS_ATOM_symbol);
    case 75: return JS_DupAtom(ctx, JS_ATOM_integer);
    case 76: return JS_DupAtom(ctx, JS_ATOM_unknown);
    case 77: return JS_DupAtom(ctx, JS_ATOM_arguments);
    case 78: return JS_DupAtom(ctx, JS_ATOM_callee);
    case 79: return JS_DupAtom(ctx, JS_ATOM_caller);
    case 80: return JS_DupAtom(ctx, JS_ATOM__eval_);
    case 81: return JS_DupAtom(ctx, JS_ATOM__ret_);
    case 82: return JS_DupAtom(ctx, JS_ATOM__var_);
    case 83: return JS_DupAtom(ctx, JS_ATOM__with_);
    case 84: return JS_DupAtom(ctx, JS_ATOM_lastIndex);
    case 85: return JS_DupAtom(ctx, JS_ATOM_target);
    case 86: return JS_DupAtom(ctx, JS_ATOM_index);
    case 87: return JS_DupAtom(ctx, JS_ATOM_input);
    case 88: return JS_DupAtom(ctx, JS_ATOM_defineProperties);
    case 89: return JS_DupAtom(ctx, JS_ATOM_apply);
    case 90: return JS_DupAtom(ctx, JS_ATOM_join);
    case 91: return JS_DupAtom(ctx, JS_ATOM_concat);
    case 92: return JS_DupAtom(ctx, JS_ATOM_split);
    case 93: return JS_DupAtom(ctx, JS_ATOM_construct);
    case 94: return JS_DupAtom(ctx, JS_ATOM_getPrototypeOf);
    case 95: return JS_DupAtom(ctx, JS_ATOM_setPrototypeOf);
    case 96: return JS_DupAtom(ctx, JS_ATOM_isExtensible);
    case 97: return JS_DupAtom(ctx, JS_ATOM_preventExtensions);
    case 98: return JS_DupAtom(ctx, JS_ATOM_has);
    case 99: return JS_DupAtom(ctx, JS_ATOM_deleteProperty);
    case 100: return JS_DupAtom(ctx, JS_ATOM_defineProperty);
    case 101: return JS_DupAtom(ctx, JS_ATOM_getOwnPropertyDescriptor);
    case 102: return JS_DupAtom(ctx, JS_ATOM_ownKeys);
    case 103: return JS_DupAtom(ctx, JS_ATOM_add);
    case 104: return JS_DupAtom(ctx, JS_ATOM_done);
    case 105: return JS_DupAtom(ctx, JS_ATOM_next);
    case 106: return JS_DupAtom(ctx, JS_ATOM_values);
    case 107: return JS_DupAtom(ctx, JS_ATOM_source);
    case 108: return JS_DupAtom(ctx, JS_ATOM_flags);
    case 109: return JS_DupAtom(ctx, JS_ATOM_global);
    case 110: return JS_DupAtom(ctx, JS_ATOM_unicode);
    case 111: return JS_DupAtom(ctx, JS_ATOM_raw);
    case 112: return JS_DupAtom(ctx, JS_ATOM_new_target);
    case 113: return JS_DupAtom(ctx, JS_ATOM_this_active_func);
    case 114: return JS_DupAtom(ctx, JS_ATOM_home_object);
    case 115: return JS_DupAtom(ctx, JS_ATOM_computed_field);
    case 116: return JS_DupAtom(ctx, JS_ATOM_static_computed_field);
    case 117: return JS_DupAtom(ctx, JS_ATOM_class_fields_init);
    case 118: return JS_DupAtom(ctx, JS_ATOM_brand);
    case 119: return JS_DupAtom(ctx, JS_ATOM_hash_constructor);
    case 120: return JS_DupAtom(ctx, JS_ATOM_as);
    case 121: return JS_DupAtom(ctx, JS_ATOM_from);
    case 122: return JS_DupAtom(ctx, JS_ATOM_meta);
    case 123: return JS_DupAtom(ctx, JS_ATOM__default_);
    case 124: return JS_DupAtom(ctx, JS_ATOM__star_);
    case 125: return JS_DupAtom(ctx, JS_ATOM_Module);
    case 126: return JS_DupAtom(ctx, JS_ATOM_then);
    case 127: return JS_DupAtom(ctx, JS_ATOM_resolve);
    case 128: return JS_DupAtom(ctx, JS_ATOM_reject);
    case 129: return JS_DupAtom(ctx, JS_ATOM_promise);
    case 130: return JS_DupAtom(ctx, JS_ATOM_proxy);
    case 131: return JS_DupAtom(ctx, JS_ATOM_revoke);
    case 132: return JS_DupAtom(ctx, JS_ATOM_async);
    case 133: return JS_DupAtom(ctx, JS_ATOM_exec);
    case 134: return JS_DupAtom(ctx, JS_ATOM_groups);
    case 135: return JS_DupAtom(ctx, JS_ATOM_status);
    case 136: return JS_DupAtom(ctx, JS_ATOM_reason);
    case 137: return JS_DupAtom(ctx, JS_ATOM_globalThis);
    case 138: return JS_DupAtom(ctx, JS_ATOM_not_equal);
    case 139: return JS_DupAtom(ctx, JS_ATOM_timed_out);
    case 140: return JS_DupAtom(ctx, JS_ATOM_ok);
    case 141: return JS_DupAtom(ctx, JS_ATOM_toJSON);
    case 142: return JS_DupAtom(ctx, JS_ATOM_Object);
    case 143: return JS_DupAtom(ctx, JS_ATOM_Array);
    case 144: return JS_DupAtom(ctx, JS_ATOM_Error);
    case 145: return JS_DupAtom(ctx, JS_ATOM_Number);
    case 146: return JS_DupAtom(ctx, JS_ATOM_String);
    case 147: return JS_DupAtom(ctx, JS_ATOM_Boolean);
    case 148: return JS_DupAtom(ctx, JS_ATOM_Symbol);
    case 149: return JS_DupAtom(ctx, JS_ATOM_Arguments);
    case 150: return JS_DupAtom(ctx, JS_ATOM_Math);
    case 151: return JS_DupAtom(ctx, JS_ATOM_JSON);
    case 152: return JS_DupAtom(ctx, JS_ATOM_Date);
    case 153: return JS_DupAtom(ctx, JS_ATOM_Function);
    case 154: return JS_DupAtom(ctx, JS_ATOM_GeneratorFunction);
    case 155: return JS_DupAtom(ctx, JS_ATOM_ForInIterator);
    case 156: return JS_DupAtom(ctx, JS_ATOM_RegExp);
    case 157: return JS_DupAtom(ctx, JS_ATOM_ArrayBuffer);
    case 158: return JS_DupAtom(ctx, JS_ATOM_SharedArrayBuffer);
    case 159: return JS_DupAtom(ctx, JS_ATOM_Uint8ClampedArray);
    case 160: return JS_DupAtom(ctx, JS_ATOM_Int8Array);
    case 161: return JS_DupAtom(ctx, JS_ATOM_Uint8Array);
    case 162: return JS_DupAtom(ctx, JS_ATOM_Int16Array);
    case 163: return JS_DupAtom(ctx, JS_ATOM_Uint16Array);
    case 164: return JS_DupAtom(ctx, JS_ATOM_Int32Array);
    case 165: return JS_DupAtom(ctx, JS_ATOM_Uint32Array);
    case 166: return JS_DupAtom(ctx, JS_ATOM_Float32Array);
    case 167: return JS_DupAtom(ctx, JS_ATOM_Float64Array);
    case 168: return JS_DupAtom(ctx, JS_ATOM_DataView);
    case 169: return JS_DupAtom(ctx, JS_ATOM_Map);
    case 170: return JS_DupAtom(ctx, JS_ATOM_Set);
    case 171: return JS_DupAtom(ctx, JS_ATOM_WeakMap);
    case 172: return JS_DupAtom(ctx, JS_ATOM_WeakSet);
    case 173: return JS_DupAtom(ctx, JS_ATOM_Map_Iterator);
    case 174: return JS_DupAtom(ctx, JS_ATOM_Set_Iterator);
    case 175: return JS_DupAtom(ctx, JS_ATOM_Array_Iterator);
    case 176: return JS_DupAtom(ctx, JS_ATOM_String_Iterator);
    case 177: return JS_DupAtom(ctx, JS_ATOM_RegExp_String_Iterator);
    case 178: return JS_DupAtom(ctx, JS_ATOM_Generator);
    case 179: return JS_DupAtom(ctx, JS_ATOM_Proxy);
    case 180: return JS_DupAtom(ctx, JS_ATOM_Promise);
    case 181: return JS_DupAtom(ctx, JS_ATOM_PromiseResolveFunction);
    case 182: return JS_DupAtom(ctx, JS_ATOM_PromiseRejectFunction);
    case 183: return JS_DupAtom(ctx, JS_ATOM_AsyncFunction);
    case 184: return JS_DupAtom(ctx, JS_ATOM_AsyncFunctionResolve);
    case 185: return JS_DupAtom(ctx, JS_ATOM_AsyncFunctionReject);
    case 186: return JS_DupAtom(ctx, JS_ATOM_AsyncGeneratorFunction);
    case 187: return JS_DupAtom(ctx, JS_ATOM_AsyncGenerator);
    case 188: return JS_DupAtom(ctx, JS_ATOM_EvalError);
    case 189: return JS_DupAtom(ctx, JS_ATOM_RangeError);
    case 190: return JS_DupAtom(ctx, JS_ATOM_ReferenceError);
    case 191: return JS_DupAtom(ctx, JS_ATOM_SyntaxError);
    case 192: return JS_DupAtom(ctx, JS_ATOM_TypeError);
    case 193: return JS_DupAtom(ctx, JS_ATOM_URIError);
    case 194: return JS_DupAtom(ctx, JS_ATOM_InternalError);
    case 195: return JS_DupAtom(ctx, JS_ATOM_Private_brand);
    case 196: return JS_DupAtom(ctx, JS_ATOM_Symbol_toPrimitive);
    case 197: return JS_DupAtom(ctx, JS_ATOM_Symbol_iterator);
    case 198: return JS_DupAtom(ctx, JS_ATOM_Symbol_match);
    case 199: return JS_DupAtom(ctx, JS_ATOM_Symbol_matchAll);
    case 200: return JS_DupAtom(ctx, JS_ATOM_Symbol_replace);
    case 201: return JS_DupAtom(ctx, JS_ATOM_Symbol_search);
    case 202: return JS_DupAtom(ctx, JS_ATOM_Symbol_split);
    case 203: return JS_DupAtom(ctx, JS_ATOM_Symbol_toStringTag);
    case 204: return JS_DupAtom(ctx, JS_ATOM_Symbol_isConcatSpreadable);
    case 205: return JS_DupAtom(ctx, JS_ATOM_Symbol_hasInstance);
    case 206: return JS_DupAtom(ctx, JS_ATOM_Symbol_species);
    case 207: return JS_DupAtom(ctx, JS_ATOM_Symbol_unscopables);
    case 208: return JS_DupAtom(ctx, JS_ATOM_Symbol_asyncIterator);
    default: return JS_ATOM_NULL;
    }
}

static const uint8_t js_bc_v1_op_map[244] = {
    [0] = OP_invalid, /* invalid */
    [1] = OP_push_i32, /* push_i32 */
    [2] = OP_push_const, /* push_const */
    [3] = OP_fclosure, /* fclosure */
    [4] = OP_push_atom_value, /* push_atom_value */
    [5] = OP_private_symbol, /* private_symbol */
    [6] = OP_undefined, /* undefined */
    [7] = OP_null, /* null */
    [8] = OP_push_this, /* push_this */
    [9] = OP_push_false, /* push_false */
    [10] = OP_push_true, /* push_true */
    [11] = OP_object, /* object */
    [12] = OP_special_object, /* special_object */
    [13] = OP_rest, /* rest */
    [14] = OP_drop, /* drop */
    [15] = OP_nip, /* nip */
    [16] = OP_nip1, /* nip1 */
    [17] = OP_dup, /* dup */
    [18] = OP_dup1, /* dup1 */
    [19] = OP_dup2, /* dup2 */
    [20] = OP_dup3, /* dup3 */
    [21] = OP_insert2, /* insert2 */
    [22] = OP_insert3, /* insert3 */
    [23] = OP_insert4, /* insert4 */
    [24] = OP_perm3, /* perm3 */
    [25] = OP_perm4, /* perm4 */
    [26] = OP_perm5, /* perm5 */
    [27] = OP_swap, /* swap */
    [28] = OP_swap2, /* swap2 */
    [29] = OP_rot3l, /* rot3l */
    [30] = OP_rot3r, /* rot3r */
    [31] = OP_rot4l, /* rot4l */
    [32] = OP_rot5l, /* rot5l */
    [33] = OP_call_constructor, /* call_constructor */
    [34] = OP_call, /* call */
    [35] = OP_tail_call, /* tail_call */
    [36] = OP_call_method, /* call_method */
    [37] = OP_tail_call_method, /* tail_call_method */
    [38] = OP_array_from, /* array_from */
    [39] = OP_apply, /* apply */
    [40] = OP_return, /* return */
    [41] = OP_return_undef, /* return_undef */
    [42] = OP_check_ctor_return, /* check_ctor_return */
    [43] = OP_check_ctor, /* check_ctor */
    [44] = OP_check_brand, /* check_brand */
    [45] = OP_add_brand, /* add_brand */
    [46] = OP_return_async, /* return_async */
    [47] = OP_throw, /* throw */
    [48] = OP_throw_error, /* throw_var */
    [49] = OP_eval, /* eval */
    [50] = OP_apply_eval, /* apply_eval */
    [51] = OP_regexp, /* regexp */
    [52] = OP_get_super, /* get_super */
    [53] = OP_import, /* import */
    [54] = OP_check_var, /* check_var */
    [55] = OP_get_var_undef, /* get_var_undef */
    [56] = OP_get_var, /* get_var */
    [57] = OP_put_var, /* put_var */
    [58] = OP_put_var_init, /* put_var_init */
    [59] = OP_put_var_strict, /* put_var_strict */
    [60] = OP_get_ref_value, /* get_ref_value */
    [61] = OP_put_ref_value, /* put_ref_value */
    [62] = OP_define_var, /* define_var */
    [63] = OP_check_define_var, /* check_define_var */
    [64] = OP_define_func, /* define_func */
    [65] = OP_get_field, /* get_field */
    [66] = OP_get_field2, /* get_field2 */
    [67] = OP_put_field, /* put_field */
    [68] = OP_get_private_field, /* get_private_field */
    [69] = OP_put_private_field, /* put_private_field */
    [70] = OP_define_private_field, /* define_private_field */
    [71] = OP_get_array_el, /* get_array_el */
    [72] = OP_get_array_el2, /* get_array_el2 */
    [73] = OP_put_array_el, /* put_array_el */
    [74] = OP_get_super_value, /* get_super_value */
    [75] = OP_put_super_value, /* put_super_value */
    [76] = OP_define_field, /* define_field */
    [77] = OP_set_name, /* set_name */
    [78] = OP_set_name_computed, /* set_name_computed */
    [79] = OP_set_proto, /* set_proto */
    [80] = OP_set_home_object, /* set_home_object */
    [81] = OP_define_array_el, /* define_array_el */
    [82] = OP_append, /* append */
    [83] = OP_copy_data_properties, /* copy_data_properties */
    [84] = OP_define_method, /* define_method */
    [85] = OP_define_method_computed, /* define_method_computed */
    [86] = OP_define_class, /* define_class */
    [87] = OP_define_class_computed, /* define_class_computed */
    [88] = OP_get_loc, /* get_loc */
    [89] = OP_put_loc, /* put_loc */
    [90] = OP_set_loc, /* set_loc */
    [91] = OP_get_arg, /* get_arg */
    [92] = OP_put_arg, /* put_arg */
    [93] = OP_set_arg, /* set_arg */
    [94] = OP_get_var_ref, /* get_var_ref */
    [95] = OP_put_var_ref, /* put_var_ref */
    [96] = OP_set_var_ref, /* set_var_ref */
    [97] = OP_set_loc_uninitialized, /* set_loc_uninitialized */
    [98] = OP_get_loc_check, /* get_loc_check */
    [99] = OP_put_loc_check, /* put_loc_check */
    [100] = OP_put_loc_check_init, /* put_loc_check_init */
    [101] = OP_get_var_ref_check, /* get_var_ref_check */
    [102] = OP_put_var_ref_check, /* put_var_ref_check */
    [103] = OP_put_var_ref_check_init, /* put_var_ref_check_init */
    [104] = OP_close_loc, /* close_loc */
    [105] = OP_if_false, /* if_false */
    [106] = OP_if_true, /* if_true */
    [107] = OP_goto, /* goto */
    [108] = OP_catch, /* catch */
    [109] = OP_gosub, /* gosub */
    [110] = OP_ret, /* ret */
    [111] = OP_to_object, /* to_object */
    [112] = OP_to_propkey, /* to_propkey */
    [113] = OP_to_propkey2, /* to_propkey2 */
    [114] = OP_with_get_var, /* with_get_var */
    [115] = OP_with_put_var, /* with_put_var */
    [116] = OP_with_delete_var, /* with_delete_var */
    [117] = OP_with_make_ref, /* with_make_ref */
    [118] = OP_with_get_ref, /* with_get_ref */
    [119] = OP_invalid, /* with_get_ref_undef */
    [120] = OP_make_loc_ref, /* make_loc_ref */
    [121] = OP_make_arg_ref, /* make_arg_ref */
    [122] = OP_make_var_ref_ref, /* make_var_ref_ref */
    [123] = OP_make_var_ref, /* make_var_ref */
    [124] = OP_for_in_start, /* for_in_start */
    [125] = OP_for_of_start, /* for_of_start */
    [126] = OP_for_await_of_start, /* for_await_of_start */
    [127] = OP_for_in_next, /* for_in_next */
    [128] = OP_for_of_next, /* for_of_next */
    [129] = OP_for_await_of_next, /* for_await_of_next */
    [130] = OP_iterator_get_value_done, /* iterator_get_value_done */
    [131] = OP_iterator_close, /* iterator_close */
    [132] = OP_iterator_close_return, /* iterator_close_return */
    [133] = OP_invalid, /* async_iterator_close */
    [134] = OP_invalid, /* async_iterator_next */
    [135] = OP_invalid, /* async_iterator_get */
    [136] = OP_initial_yield, /* initial_yield */
    [137] = OP_yield, /* yield */
    [138] = OP_yield_star, /* yield_star */
    [139] = OP_async_yield_star, /* async_yield_star */
    [140] = OP_await, /* await */
    [141] = OP_neg, /* neg */
    [142] = OP_plus, /* plus */
    [143] = OP_dec, /* dec */
    [144] = OP_inc, /* inc */
    [145] = OP_post_dec, /* post_dec */
    [146] = OP_post_inc, /* post_inc */
    [147] = OP_dec_loc, /* dec_loc */
    [148] = OP_inc_loc, /* inc_loc */
    [149] = OP_add_loc, /* add_loc */
    [150] = OP_not, /* not */
    [151] = OP_lnot, /* lnot */
    [152] = OP_typeof, /* typeof */
    [153] = OP_delete, /* delete */
    [154] = OP_delete_var, /* delete_var */
    [155] = OP_mul, /* mul */
    [156] = OP_div, /* div */
    [157] = OP_mod, /* mod */
    [158] = OP_add, /* add */
    [159] = OP_sub, /* sub */
    [160] = OP_pow, /* pow */
    [161] = OP_shl, /* shl */
    [162] = OP_sar, /* sar */
    [163] = OP_shr, /* shr */
    [164] = OP_lt, /* lt */
    [165] = OP_lte, /* lte */
    [166] = OP_gt, /* gt */
    [167] = OP_gte, /* gte */
    [168] = OP_instanceof, /* instanceof */
    [169] = OP_in, /* in */
    [170] = OP_eq, /* eq */
    [171] = OP_neq, /* neq */
    [172] = OP_strict_eq, /* strict_eq */
    [173] = OP_strict_neq, /* strict_neq */
    [174] = OP_and, /* and */
    [175] = OP_xor, /* xor */
    [176] = OP_or, /* or */
    [177] = OP_is_undefined_or_null, /* is_undefined_or_null */
    [178] = OP_nop, /* nop */
    [179] = OP_push_minus1, /* push_minus1 */
    [180] = OP_push_0, /* push_0 */
    [181] = OP_push_1, /* push_1 */
    [182] = OP_push_2, /* push_2 */
    [183] = OP_push_3, /* push_3 */
    [184] = OP_push_4, /* push_4 */
    [185] = OP_push_5, /* push_5 */
    [186] = OP_push_6, /* push_6 */
    [187] = OP_push_7, /* push_7 */
    [188] = OP_push_i8, /* push_i8 */
    [189] = OP_push_i16, /* push_i16 */
    [190] = OP_push_const8, /* push_const8 */
    [191] = OP_fclosure8, /* fclosure8 */
    [192] = OP_push_empty_string, /* push_empty_string */
    [193] = OP_get_loc8, /* get_loc8 */
    [194] = OP_put_loc8, /* put_loc8 */
    [195] = OP_set_loc8, /* set_loc8 */
    [196] = OP_get_loc0, /* get_loc0 */
    [197] = OP_get_loc1, /* get_loc1 */
    [198] = OP_get_loc2, /* get_loc2 */
    [199] = OP_get_loc3, /* get_loc3 */
    [200] = OP_put_loc0, /* put_loc0 */
    [201] = OP_put_loc1, /* put_loc1 */
    [202] = OP_put_loc2, /* put_loc2 */
    [203] = OP_put_loc3, /* put_loc3 */
    [204] = OP_set_loc0, /* set_loc0 */
    [205] = OP_set_loc1, /* set_loc1 */
    [206] = OP_set_loc2, /* set_loc2 */
    [207] = OP_set_loc3, /* set_loc3 */
    [208] = OP_get_arg0, /* get_arg0 */
    [209] = OP_get_arg1, /* get_arg1 */
    [210] = OP_get_arg2, /* get_arg2 */
    [211] = OP_get_arg3, /* get_arg3 */
    [212] = OP_put_arg0, /* put_arg0 */
    [213] = OP_put_arg1, /* put_arg1 */
    [214] = OP_put_arg2, /* put_arg2 */
    [215] = OP_put_arg3, /* put_arg3 */
    [216] = OP_set_arg0, /* set_arg0 */
    [217] = OP_set_arg1, /* set_arg1 */
    [218] = OP_set_arg2, /* set_arg2 */
    [219] = OP_set_arg3, /* set_arg3 */
    [220] = OP_get_var_ref0, /* get_var_ref0 */
    [221] = OP_get_var_ref1, /* get_var_ref1 */
    [222] = OP_get_var_ref2, /* get_var_ref2 */
    [223] = OP_get_var_ref3, /* get_var_ref3 */
    [224] = OP_put_var_ref0, /* put_var_ref0 */
    [225] = OP_put_var_ref1, /* put_var_ref1 */
    [226] = OP_put_var_ref2, /* put_var_ref2 */
    [227] = OP_put_var_ref3, /* put_var_ref3 */
    [228] = OP_set_var_ref0, /* set_var_ref0 */
    [229] = OP_set_var_ref1, /* set_var_ref1 */
    [230] = OP_set_var_ref2, /* set_var_ref2 */
    [231] = OP_set_var_ref3, /* set_var_ref3 */
    [232] = OP_get_length, /* get_length */
    [233] = OP_if_false8, /* if_false8 */
    [234] = OP_if_true8, /* if_true8 */
    [235] = OP_goto8, /* goto8 */
    [236] = OP_goto16, /* goto16 */
    [237] = OP_call0, /* call0 */
    [238] = OP_call1, /* call1 */
    [239] = OP_call2, /* call2 */
    [240] = OP_call3, /* call3 */
    [241] = OP_is_undefined, /* is_undefined */
    [242] = OP_is_null, /* is_null */
    [243] = OP_typeof_is_function, /* is_function */
};
