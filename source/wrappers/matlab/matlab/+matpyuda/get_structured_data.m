%% This may be slow! maybe better to transverse the python object and only extract the matlab data required... 
%
%% better to replace two-level system with a check for pyuda type StructuredData. Then only need a single recursive function.
%
%% top-level function to filter whether the returned structured object has a top-level data field
%% before the usual "children" fields are 
%function s = get_uda_structured_data(pyuda_object)
%  if py.hasattr(pyuda_object, "data")
%    atts = fieldnames(pyuda_object);
%    protected_fields = ["data"];
%    for i = 1: numel(atts)
%      if any(strcmp(protected_fields, atts(i)))
%        continue
%      end
%      name = atts{i};
%      %disp(name);
%      s.(name) = matpyuda.get_attribute_value(pyuda_object.(name));
%    end
%    s.data = get_uda_structured_data2(pyuda_object.data);
%  else
%    s = get_uda_structured_data2(pyuda_object);
%  end
%end 
%
%
%% main recursive unpacking function to generate the matlab structured object
%function s = get_uda_structured_data2(pyuda_object)
%  s = struct;
%  atts = fieldnames(pyuda_object);
%  protected_fields = ["children"];
%  for i = 1: numel(atts)
%    if any(strcmp(protected_fields, atts(i)))
%      continue
%    end
%    name = atts{i};
%    %disp(name);
%    s.(name) = matpyuda.get_attribute_value(pyuda_object.(name));
%  end
%  if (py.hasattr(pyuda_object, "children") and length(pyuda_object.children) > 0 )
%    n_children = length(pyuda_object.children);
%    for i = n_children:-1:1
%      s.children(i) = get_uda_structured_data2(pyuda_object.children{i});
%    end
%  end
%end

% single function implementation. currently slow...
% think need to create lists of sub-structures and only traverse down the level once that node is otherwise complete
% otherwise visiting each node multiple times.

function s = get_structured_data(pyuda_object)
  s = struct;
  atts = fieldnames(pyuda_object);
  for i = 1: numel(atts)
    name = atts{i};
    value = pyuda_object.(name);
    if isa(value, 'py.list') && length(value) == 0
      s.(name) = [];
      continue
    end
    if isa(value, 'py.pyuda._structured.StructuredData')
      s.(name) = matpyuda.get_structured_data(value);
    elseif isa(value, 'py.list') && ...
        isa(value{1}, 'py.pyuda._structured.StructuredData')
      n_children = length(value);
      % NOTE dictionaries only available from matlab 2022b
      s.(name) = dictionary;
      for j = n_children:-1:1
        item = value{j};
        if py.hasattr(item, "name")
          key = string(item.name);
        elseif py.hasattr(item, "label")
          key = string(item.label);
        elseif py.hasattr(item, "title")
          key = string(item.title);
        else
          key = int2str(j);
        end
        s.(name)(key) = matpyuda.get_structured_data(item);
      end
    else
      s.(name) = matpyuda.get_attribute_value(value);
    end
  end
end
