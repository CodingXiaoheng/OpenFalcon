// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"

class JQBaseRef;
class JQBaseObject;
class JQTemplate;
class JQObjectTemplate;
class JQFunctionTemplate;
class JQPublishObject;
class JQFunctionCallbackInfo;
class JQAsyncCallbackInfo;

class JQReturnValue {
public:
    JSContext *mCtx = nullptr;      // +0
    JSValue mVal = JS_UNDEFINED;    // +8..23

    JQReturnValue() = default;
    explicit JQReturnValue(JSContext *ctx) : mCtx(ctx), mVal(JS_UNDEFINED) {}

    void Set(JSValue val) {
        if (mCtx && !JS_IsUndefined(mVal)) {
            JS_FreeValue(mCtx, mVal);
        }
        mVal = val;
    }
    void Set(bool v) { Set(JS_NewBool(mCtx, v ? 1 : 0)); }
    void Set(int32_t v) { Set(JS_NewInt32(mCtx, v)); }
    void Set(uint32_t v) { Set(JS_NewUint32(mCtx, v)); }
    void Set(double v) { Set(JS_NewFloat64(mCtx, v)); }
    void Set(const std::string &s) {
        if (mCtx) Set(JS_NewStringLen(mCtx, s.data(), s.size()));
    }
    void SetNull() { Set(JS_NULL); }
    void SetUndefined() { Set(JS_UNDEFINED); }
    void ThrowTypeError(const char *msg) {
        if (mCtx) Set(JS_ThrowTypeError(mCtx, "%s", msg ? msg : "TypeError"));
    }
    void ThrowInternalError(const char *msg) {
        if (mCtx) Set(JS_ThrowInternalError(mCtx, "%s", msg ? msg : "InternalError"));
    }
    JSValue Get() const { return mVal; }
};
static_assert(sizeof(JQReturnValue) == 24, "JQReturnValue ABI size must be 24");

class JQFunctionCallbackInfo {
public:
    JSContext *mCtx = nullptr;          // +0
    int mArgc = 0;                      // +8
    JSValue *mArgv = nullptr;           // +16
    JSValue mThisVal = JS_UNDEFINED;    // +24..39
    JSValue mHolderVal = JS_UNDEFINED;  // +40..55
    JSValue mNewTarget = JS_UNDEFINED;  // +56..71
    bool mIsConstructorCall = false;    // +72
    JQReturnValue mReturnValue;         // +80..103

    JSContext *GetContext() const { return mCtx; }
    int Length() const { return mArgc; }
    JSValue operator[](int idx) const {
        return (idx >= 0 && idx < mArgc && mArgv) ? mArgv[idx] : JS_UNDEFINED;
    }
    JSValue This() const { return mThisVal; }
    JSValue Holder() const { return mHolderVal; }
    bool IsConstructorCall() const { return mIsConstructorCall; }
    JQReturnValue &GetReturnValue() { return mReturnValue; }
};
static_assert(offsetof(JQFunctionCallbackInfo, mThisVal) == 24, "mThisVal offset must be 24");
static_assert(offsetof(JQFunctionCallbackInfo, mHolderVal) == 40, "mHolderVal offset must be 40");
static_assert(offsetof(JQFunctionCallbackInfo, mReturnValue) == 80, "mReturnValue offset must be 80");
static_assert(sizeof(JQFunctionCallbackInfo) == 104, "JQFunctionCallbackInfo ABI size must be 104");

class JQAsyncCallbackInfo {
public:
    uint32_t mCallbackId = 0;                       // +0
    std::string mParamsJson;                        // +8..39
    JQuick::weakref_impl *mThisWeak = nullptr;      // +40
    JQuick::weakref_impl *mHolderWeak = nullptr;    // +48

    JQAsyncCallbackInfo() = default;
    JQAsyncCallbackInfo(const JQAsyncCallbackInfo &other);
    JQAsyncCallbackInfo &operator=(const JQAsyncCallbackInfo &other);
    ~JQAsyncCallbackInfo();

    const std::string &params() const { return mParamsJson; }
    void postCallbackJSON(const std::string &json);
};
static_assert(offsetof(JQAsyncCallbackInfo, mParamsJson) == 8, "mParamsJson offset must be 8");
static_assert(offsetof(JQAsyncCallbackInfo, mThisWeak) == 40, "mThisWeak offset must be 40");
static_assert(sizeof(JQAsyncCallbackInfo) == 56, "JQAsyncCallbackInfo ABI size must be 56");

class JQBaseRef : public JQuick::REF_BASE {
public:
    JQuick::sp<JQuick::Handler> mHandler;   // +16
    uint64_t mThreadId = 0;                 // +24

    JQBaseRef();
    ~JQBaseRef() override;

    static int __js_init_ref_class(JSContext *ctx);
    static void __js_ref_finalizer(JSRuntime *rt, JSValue val);
    static void __js_ref_gc_mark(JSRuntime *rt, JSValue val, JS_MarkFunc *mark_func);
    static JSValue NewRefObject(JSContext *ctx, JQBaseRef *ref);
    static JQBaseRef *FromJSObject(JSValue val);
};
static_assert(sizeof(JQBaseRef) == 32, "JQBaseRef ABI size must be 32");

class JQBaseObject : public JQBaseRef {
public:
    JSContext *mCtx = nullptr;                                                                          // +32
    JSValue mJsObj = JS_UNDEFINED;                                                                      // +40..55
    std::map<uint32_t, std::vector<std::pair<int, JSValue>>> mSignalListeners;                          // +56..103
    uint32_t mNextCallbackId = 0;                                                                       // +104
    std::map<uint32_t, JSValue> mCallbacks;                                                             // +112..159
    std::vector<std::function<void(JQBaseObject *, JSContext *)>> mGCCollectHooks;                      // +160..183
    std::vector<std::function<void(JQBaseObject *, JSRuntime *, JSValue, JS_MarkFunc *)>> mGCMarkHooks; // +184..207

    JQBaseObject(JSContext *ctx = nullptr, JSValue jsObj = JS_UNDEFINED);
    ~JQBaseObject() override;

    virtual void OnInit();
    virtual void OnCtor(JQFunctionCallbackInfo &info);
    virtual void OnGCCollect();
    virtual void OnGCMark(JSRuntime *rt, JSValue val, JS_MarkFunc *mark_func);

    JSContext *getContext() const { return mCtx; }
    JSValue getJSObject() const { return mJsObj; }

    void _on_js_attach(JSContext *ctx, JSValue val);
    void _on_js_detach();
    void __OnGCCollect();
    void __OnGCMark(JSRuntime *rt, JSValue val, JS_MarkFunc *mark_func);
    void _on_js_gc_mark(JSRuntime *rt, JSValue val, JS_MarkFunc *mark_func);
    void hookGCCollect(std::function<void(JQBaseObject *, JSContext *)> fn);
    void hookGCMark(std::function<void(JQBaseObject *, JSRuntime *, JSValue, JS_MarkFunc *)> fn);

    uint32_t _AddCallback(JSContext *ctx, JSValue cb);
    void _OnCallbackJSON(uint32_t callbackId, const std::string &json);

    static int __js_init_object_class(JSContext *ctx);
    static void __js_object_finalizer(JSRuntime *rt, JSValue val);
    static void __js_object_gc_mark(JSRuntime *rt, JSValue val, JS_MarkFunc *mark_func);
    static JSValue NewObject(JSContext *ctx, JQBaseObject *obj);
    static JQBaseObject *FromJSObject(JSValue val);
    static JSValue _SignalSubscribe(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data);
    static JSValue _SignalUnsubscribe(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data);
    static void _SignalDoPublish(JQBaseObject *obj, unsigned int prop, JSContext *ctx, std::vector<JSValue> &args);
};
static_assert(offsetof(JQBaseObject, mCtx) == 32, "mCtx offset must be 32");
static_assert(offsetof(JQBaseObject, mSignalListeners) == 56, "mSignalListeners offset must be 56");
static_assert(offsetof(JQBaseObject, mNextCallbackId) == 104, "mNextCallbackId offset must be 104");
static_assert(offsetof(JQBaseObject, mCallbacks) == 112, "mCallbacks offset must be 112");
static_assert(offsetof(JQBaseObject, mGCCollectHooks) == 160, "mGCCollectHooks offset must be 160");
static_assert(offsetof(JQBaseObject, mGCMarkHooks) == 184, "mGCMarkHooks offset must be 184");
static_assert(sizeof(JQBaseObject) == 208, "JQBaseObject ABI size must be 208 (0xD0)");

class JQTemplate : public JQBaseObject {
public:
    JSContext *mTplCtx = nullptr;   // +208

    explicit JQTemplate(JSContext *ctx);
    ~JQTemplate() override;
};
static_assert(sizeof(JQTemplate) == 216, "JQTemplate ABI size must be 216");

class JQObjectProperty {
public:
    enum PropType : int {
        PROP_NONE = 0,
        PROP_CFUNC_GETSET = 1,
        PROP_TPL_GETSET = 2,
        PROP_FN_GETSET = 3,
        PROP_CFUNC = 4,
        PROP_FUNC_TPL = 5,
        PROP_FN_CB = 6,
        PROP_OBJ_TPL = 7,
        PROP_BOOL = 8,
        PROP_INT32 = 9,
        PROP_UINT32 = 10,
        PROP_FLOAT64 = 11,
        PROP_STRING = 12,
        PROP_SIGNAL = 13,
        PROP_PROP_SIGNAL = 14,
        PROP_ASYNC = 15,
    };

    int type = 0;                                                           // +0
    JSCFunction *c_getter = nullptr;                                        // +8
    JQuick::sp<JQFunctionTemplate> tpl_getter;                              // +16
    JSCFunction *c_setter = nullptr;                                        // +24
    JQuick::sp<JQFunctionTemplate> tpl_setter;                              // +32
    std::function<void(JQFunctionCallbackInfo &)> fn_getter;                // +40..71
    std::function<void(JQFunctionCallbackInfo &)> fn_setter;                // +72..103
    int flags = 0;                                                          // +104
    union {
        bool val_bool;
        int32_t val_i32;
        uint32_t val_u32;
        double val_f64;
        uint64_t raw;
    } u = {0};                                                              // +112
    JQuick::sp<JQObjectTemplate> obj_tpl;                                   // +120
    std::string str_val;                                                    // +128..159
    std::function<void(JQBaseObject *, uint32_t)> fn_signal_binder;         // +160..191
    std::function<void(JQFunctionCallbackInfo &)> fn_prop_sig_setter;       // +192..223
    std::function<void(JQFunctionCallbackInfo &)> fn_prop_sig_getter;       // +224..255
    std::function<void(JQAsyncCallbackInfo &)> fn_async;                    // +256..287

    JQObjectProperty();
    JQObjectProperty(const JQObjectProperty &other);
    JQObjectProperty &operator=(const JQObjectProperty &other) = default;
    ~JQObjectProperty();
};
static_assert(offsetof(JQObjectProperty, fn_getter) == 40, "fn_getter offset must be 40");
static_assert(offsetof(JQObjectProperty, fn_setter) == 72, "fn_setter offset must be 72");
static_assert(offsetof(JQObjectProperty, flags) == 104, "flags offset must be 104");
static_assert(offsetof(JQObjectProperty, u) == 112, "u offset must be 112");
static_assert(offsetof(JQObjectProperty, obj_tpl) == 120, "obj_tpl offset must be 120");
static_assert(offsetof(JQObjectProperty, str_val) == 128, "str_val offset must be 128");
static_assert(offsetof(JQObjectProperty, fn_signal_binder) == 160, "fn_signal_binder offset must be 160");
static_assert(offsetof(JQObjectProperty, fn_async) == 256, "fn_async offset must be 256");
static_assert(sizeof(JQObjectProperty) == 288, "JQObjectProperty ABI size must be 288 (0x120)");

class JQObjectTemplate : public JQTemplate {
public:
    int mInternalFieldCount = 0;                        // +216
    std::map<uint32_t, JQObjectProperty> mProperties;   // +224..271
    std::function<JQBaseObject *()> mObjCreator;        // +272..303
    std::string mModuleName;                            // +304..335

    explicit JQObjectTemplate(JSContext *ctx);
    ~JQObjectTemplate() override;

    static JQuick::sp<JQObjectTemplate> New(JSContext *ctx);

    JQObjectProperty *_setProperty(unsigned int prop, const JQObjectProperty &val);
    void _Set(const char *name, std::function<void(JQFunctionCallbackInfo &)> fn, int flags = JS_PROP_C_W_E);
    void _Set(unsigned int prop, std::function<void(JQFunctionCallbackInfo &)> fn, int flags = JS_PROP_C_W_E);
    JQObjectProperty *_SetAsync(const char *name, std::function<void(JQAsyncCallbackInfo &)> fn, int flags = JS_PROP_C_W_E);
    JQObjectProperty *_SetAsync(unsigned int prop, std::function<void(JQAsyncCallbackInfo &)> fn, int flags = JS_PROP_C_W_E);
    void SetAccessor(unsigned int prop,
                     std::function<void(JQFunctionCallbackInfo &)> getter,
                     std::function<void(JQFunctionCallbackInfo &)> setter,
                     int flags = JS_PROP_C_W_E);

    void SetObjectCreator(std::function<JQBaseObject *()> creator) {
        mObjCreator = std::move(creator);
    }
    bool _hasAsyncProperty() const;
    JSValue NewInstance(bool forceBaseObj = false);
    void injectProperties(JSValue targetObj, int dataLen, JSValue *dataArr, JQBaseObject *cppObj);

    static JSValue Caller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
                          int propAtom, int isSetter, JSValue *func_data);
    static JSValue FuncCaller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
                              int magic, JSValue *func_data);
    static JSValue GetterCaller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
                                int magic, JSValue *func_data);
    static JSValue SetterCaller(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv,
                                int magic, JSValue *func_data);
};
static_assert(offsetof(JQObjectTemplate, mProperties) == 224, "mProperties offset must be 224");
static_assert(offsetof(JQObjectTemplate, mObjCreator) == 272, "mObjCreator offset must be 272");
static_assert(offsetof(JQObjectTemplate, mModuleName) == 304, "mModuleName offset must be 304");
static_assert(sizeof(JQObjectTemplate) == 336, "JQObjectTemplate ABI size must be 336 (0x150)");

class JQFunctionTemplate : public JQTemplate {
public:
    std::function<void(JQFunctionCallbackInfo &)> mCallHandler; // +216..247
    JQuick::sp<JQObjectTemplate> mInstanceTpl;                  // +248
    JQuick::sp<JQObjectTemplate> mProtoTpl;                     // +256
    std::string mClassName;                                     // +264..295

    JQFunctionTemplate(JSContext *ctx, const std::string &className);
    ~JQFunctionTemplate() override;

    static JQuick::sp<JQFunctionTemplate> New(JSContext *ctx, const std::string &className = "");

    JQuick::sp<JQObjectTemplate> InstanceTemplate();
    JQuick::sp<JQObjectTemplate> PrototypeTemplate();
    JSValue GetFunction();

    static JSValue InstanceCtor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv,
                                int magic, JSValue *func_data);
};
static_assert(offsetof(JQFunctionTemplate, mInstanceTpl) == 248, "mInstanceTpl offset must be 248");
static_assert(offsetof(JQFunctionTemplate, mProtoTpl) == 256, "mProtoTpl offset must be 256");
static_assert(offsetof(JQFunctionTemplate, mClassName) == 264, "mClassName offset must be 264");
static_assert(sizeof(JQFunctionTemplate) == 296, "JQFunctionTemplate ABI size must be 296 (0x128)");

class JQPublishObject : public JQBaseObject {
public:
    std::map<std::string, std::vector<std::pair<int, JSValue>>> mTopicListeners; // +208..255
    uint32_t mNextToken = 0;                                                     // +256

    JQPublishObject();
    ~JQPublishObject() override;

    virtual void onSubscribe(const char *topic);
    virtual void onUnsubscribe(const char *topic);

    void _SubscribeTopic(JQFunctionCallbackInfo &info);
    void _UnsubscribeTopic(JQFunctionCallbackInfo &info);
};

class JQValue {
public:
    JSContext *mCtx = nullptr;      // +0
    JSValue mVal = JS_UNDEFINED;    // +8..23
    bool mAutoFree = false;         // +24

    JQValue() = default;
    JQValue(JSContext *ctx, JSValue val, bool autoFree = false)
        : mCtx(ctx), mVal(val), mAutoFree(autoFree) {}
    ~JQValue();
};
static_assert(sizeof(JQValue) == 32, "JQValue ABI size must be 32");

class JQObject : public JQValue {
public:
    std::map<std::string, JSValue> mKeyValueMap;    // +40..87 (after 8-byte vptr + 32-byte JQValue)

    JQObject() = default;
    JQObject(JSContext *ctx, JSValue val, bool autoFree = false)
        : JQValue(ctx, val, autoFree) {}
    virtual ~JQObject();

    void _clearKeyValueMap();
    bool _tryExtract();
    JSValue getValue(const std::string &key);
    bool getBool(const std::string &key);
    std::string getString(const std::string &key);
};
static_assert(sizeof(JQObject) == 88, "JQObject ABI size must be 88");

#pragma GCC diagnostic pop
