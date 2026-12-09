#include "rt_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * `Promise.withResolvers`, `Promise.all` / `allSettled` / `race` / `any`.
 *
 * Split from `xt_promise.c` to keep each runtime file under the repository line
 * budget; it only needs the public promise surface (`xt_promise_create`,
 * `xt_promise_fulfill`, `xt_promise_reject_value`, `xt_promise_state_of`,
 * `xt_promise_value_of`, `xt_promise_observe_value`). Combinators here consume
 * an array, and `xt_await` does the waiting so a pending element suspends the
 * calling coroutine instead of blocking.
 */

static xt_value xt_promise_with_resolvers_resolve(xt_value thisValue, xt_value env, int32_t argc,
                                                  xt_value *argv) {
  (void)thisValue;
  xt_promise_fulfill(xt_closure_env(env, 0), xt_arg_at(argc, argv, 0));
  return XT_UNDEFINED;
}

static xt_value xt_promise_with_resolvers_reject(xt_value thisValue, xt_value env, int32_t argc,
                                                 xt_value *argv) {
  (void)thisValue;
  xt_promise_reject_value(xt_closure_env(env, 0), xt_arg_at(argc, argv, 0));
  return XT_UNDEFINED;
}

xt_value xt_promise_static(xt_value name, int32_t argc, xt_value *argv) {
  const char *fn = xt_string_data(name);
  if (!fn) return XT_UNDEFINED;
  if (strcmp(fn, "withResolvers") == 0) {
    xt_value promise = xt_promise_create();
    xt_value environment[1] = {promise};
    xt_value result = xt_object_new();
    xt_object_set(result, xt_string_from_cstr("promise"), promise);
    xt_object_set(result, xt_string_from_cstr("resolve"),
                  xt_closure_new((void *)xt_promise_with_resolvers_resolve, 1, environment));
    xt_object_set(result, xt_string_from_cstr("reject"),
                  xt_closure_new((void *)xt_promise_with_resolvers_reject, 1, environment));
    return result;
  }
  if (strcmp(fn, "resolve") == 0) return xt_promise_resolve(xt_arg_at(argc, argv, 0));
  if (strcmp(fn, "reject") == 0) return xt_promise_reject(xt_arg_at(argc, argv, 0));
  if (strcmp(fn, "all") == 0 || strcmp(fn, "allSettled") == 0 || strcmp(fn, "race") == 0 ||
      strcmp(fn, "any") == 0) {
    xt_value iterable = xt_arg_at(argc, argv, 0);
    int all = strcmp(fn, "all") == 0 || strcmp(fn, "allSettled") == 0;
    xt_value result = xt_promise_create();
    xt_value values = xt_array_new(0, NULL);
    if (!XT_IS_ARRAY(iterable)) {
      /* The combinators are defined over any iterable, and a non-iterable
       * argument rejects the returned promise instead of reading as empty. */
      if (!xt_value_is_iterable(iterable)) {
        xt_value message = xt_string_from_cstr("Promise combinator argument is not iterable");
        xt_promise_reject_value(result, xt_type_error_ctor(1, &message));
        return result;
      }
      xt_value items = xt_array_new(0, NULL);
      xt_value iterator = xt_iter_open(iterable);
      for (int32_t i = 0;; i++) {
        if (!xt_truthy(xt_iter_has(iterator, xt_number((double)i)))) break;
        xt_array_push(items, xt_iter_value(iterator, xt_number((double)i)));
      }
      iterable = items;
    }
    {
      xt_array *array = xt_as_array(iterable);
      int anyRejected = 0;
      xt_value reasons = xt_array_new(0, NULL);
      for (uint32_t i = 0; i < array->length; i++) {
        xt_value item = array->items[i];
        /* The combinator reads every element's outcome, including a rejection
         * it forwards to its own result. */
        xt_promise_observe_value(item);
        int state = xt_promise_state_of(item);
        int rejected = state == XT_PROMISE_REJECTED;
        if (strcmp(fn, "allSettled") == 0) {
          /* A settled entry records its value/reason, not the promise object.
           * (A still-pending entry is recorded as-is; see the deviations doc.) */
          int settledAlready = rejected || state == XT_PROMISE_FULFILLED;
          xt_value outcome = settledAlready ? xt_promise_value_of(item) : item;
          xt_value record = xt_object_new();
          xt_object_set(record, xt_string_from_cstr("status"),
                        xt_string_from_cstr(rejected ? "rejected" : "fulfilled"));
          xt_object_set(record, xt_string_from_cstr(rejected ? "reason" : "value"), outcome);
          xt_array_push(values, record);
          continue;
        }
        if (rejected) {
          if (strcmp(fn, "any") == 0) {
            anyRejected++;
            xt_array_push(reasons, xt_promise_value_of(item));
            continue;
          }
          xt_promise_reject_value(result, xt_promise_value_of(item));
          return result;
        }
        xt_value settled;
        if (xt_promise_state_of(item) == XT_PROMISE_FULFILLED) {
          settled = xt_promise_value_of(item);
        } else {
          settled = xt_await(item);
        }
        if (strcmp(fn, "any") == 0 || strcmp(fn, "race") == 0) {
          xt_promise_fulfill(result, settled);
          return result;
        }
        xt_array_push(values, settled);
      }
      if (strcmp(fn, "any") == 0 && anyRejected > 0) {
        xt_value ctorArgv[2];
        ctorArgv[0] = reasons;
        ctorArgv[1] = xt_string_from_cstr("All promises were rejected");
        xt_promise_reject_value(result, xt_aggregate_error_ctor(2, ctorArgv));
        return result;
      }
    }
    if (all) {
      xt_promise_fulfill(result, values);
      return result;
    }
    if (strcmp(fn, "any") == 0) {
      /* No entries: every promise was rejected, with an empty error list. */
      xt_value ctorArgv[2];
      ctorArgv[0] = xt_array_new(0, NULL);
      ctorArgv[1] = xt_string_from_cstr("All promises were rejected");
      xt_promise_reject_value(result, xt_aggregate_error_ctor(2, ctorArgv));
      return result;
    }
    /* Promise.race over no entries never settles, like JavaScript. */
    return result;
  }
  return XT_UNDEFINED;
}
