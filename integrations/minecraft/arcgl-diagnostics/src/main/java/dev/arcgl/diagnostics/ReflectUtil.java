package dev.arcgl.diagnostics;

import java.lang.reflect.Field;
import java.lang.reflect.Method;

/** Small reflection helper for optional mod internals; failures are reported by callers, never invented. */
final class ReflectUtil {
    private ReflectUtil() {}

    static Class<?> cls(String name) throws ClassNotFoundException {
        return Class.forName(name, false, ReflectUtil.class.getClassLoader());
    }

    static Field findField(Class<?> type, String name) throws NoSuchFieldException {
        Class<?> c = type;
        while (c != null) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {
                c = c.getSuperclass();
            }
        }
        throw new NoSuchFieldException(type.getName() + "." + name);
    }

    static Object field(Object target, String name) throws Exception {
        if (target == null) return null;
        return findField(target.getClass(), name).get(target);
    }

    static Object staticField(String className, String name) throws Exception {
        Class<?> c = cls(className);
        return findField(c, name).get(null);
    }

    static Object call(Object target, String name, Class<?>[] types, Object... args) throws Exception {
        if (target == null) return null;
        Method m = findMethod(target.getClass(), name, types);
        return m.invoke(target, args);
    }

    static Object callStatic(String className, String name, Class<?>[] types, Object... args) throws Exception {
        Class<?> c = cls(className);
        Method m = findMethod(c, name, types);
        return m.invoke(null, args);
    }

    static Method findMethod(Class<?> type, String name, Class<?>[] types) throws NoSuchMethodException {
        Class<?> c = type;
        while (c != null) {
            try {
                Method m = c.getDeclaredMethod(name, types);
                m.setAccessible(true);
                return m;
            } catch (NoSuchMethodException ignored) {
                c = c.getSuperclass();
            }
        }
        throw new NoSuchMethodException(type.getName() + "." + name);
    }
}
